// What the page costs: Lighthouse medians, then frames, view age and input delay while a recording plays.
// Everything runs one after the other, because parallel browsers would slow each other.
import { chromium } from 'playwright';
import lighthouse, { desktopConfig } from 'lighthouse';
import { settled } from './kit.mjs';

const { url, runs } = JSON.parse(process.argv[2]);
const PORT = 9333 + (process.pid % 500);
const sorted = (v) => [...v].sort((a, b) => a - b);
const at = (v, q) => (v.length ? sorted(v)[Math.min(v.length - 1, Math.floor(q * v.length))] : null);
const round = (x, d = 1) => (x === null ? null : Number(x.toFixed(d)));

async function lab(browserPort) {
  const out = [];
  for (const [page, hash] of [['overview', ''], ['evidence', '#/evidence?mode=native']]) {
    for (const form of ['desktop', 'mobile']) {
      const all = [];
      for (let i = 0; i < runs; ++i) {
        const { lhr } = await lighthouse(url + hash, { port: browserPort, logLevel: 'error', onlyCategories: ['performance', 'accessibility', 'best-practices'] }, form === 'desktop' ? desktopConfig : undefined);
        if (lhr.runtimeError) throw new Error(lhr.runtimeError.message);
        const ms = (id) => lhr.audits[id].numericValue;
        all.push({
          performance: lhr.categories.performance.score * 100, accessibility: lhr.categories.accessibility.score * 100, best_practices: lhr.categories['best-practices'].score * 100,
          lcp_ms: ms('largest-contentful-paint'), cls: ms('cumulative-layout-shift'), tbt_ms: ms('total-blocking-time'), fcp_ms: ms('first-contentful-paint'), bytes: ms('total-byte-weight'),
          failed: Object.values(lhr.audits).filter((a) => a.score !== null && a.score < 0.9 && a.scoreDisplayMode !== 'informative').map((a) => a.id),
        });
      }
      const median = Object.fromEntries(Object.keys(all[0]).filter((k) => k !== 'failed').map((k) => [k, round(at(all.map((r) => r[k]), 0.5), k === 'cls' ? 4 : 1)]));
      out.push({ page, form, runs, median, performance_each: all.map((r) => Math.round(r.performance)), below_90_percent: [...new Set(all.flatMap((r) => r.failed))] });
    }
  }
  return out;
}

async function playback(browser, { name, viewport, slowdown, seconds }) {
  const page = await browser.newPage({ viewport });
  await page.addInitScript(() => {
    const seen = (globalThis.seen = { tasks: [], events: [], frames: [], waiting: 0, most: 0 });
    new PerformanceObserver((l) => seen.tasks.push(...l.getEntries().map((e) => e.duration))).observe({ type: 'longtask', buffered: true });
    new PerformanceObserver((l) => seen.events.push(...l.getEntries().filter((e) => e.interactionId).map((e) => e.duration))).observe({ type: 'event', durationThreshold: 16, buffered: true });
    const Real = globalThis.Worker;
    globalThis.Worker = class extends Real {
      constructor(...a) { super(...a); this.addEventListener('message', () => { --seen.waiting; }); }
      postMessage(...a) { seen.most = Math.max(seen.most, ++seen.waiting); super.postMessage(...a); }
    };
  });
  const cdp = await page.context().newCDPSession(page);
  await cdp.send('Emulation.setCPUThrottlingRate', { rate: slowdown });
  await page.goto(`${url}#/recovery`);
  await settled(page);
  await page.evaluate(() => {
    seen.tasks.length = seen.events.length = seen.most = 0;
    const tick = (t) => { seen.frames.push(t); requestAnimationFrame(tick); };
    requestAnimationFrame(tick);
  });
  const presses = [];
  const until = Date.now() + seconds * 1000;
  await page.getByRole('button', { name: 'Play', exact: true }).click();
  // Interactions while it plays: choose a strategy, which has to answer between two views.
  for (let i = 0; Date.now() < until; ++i) {
    await page.waitForTimeout(350);
    await page.locator('.strategies button').nth(i % 4).click();
    presses.push(i);
  }
  await page.getByRole('button', { name: /^(Pause|Play from the start)$/ }).click();
  const got = await page.evaluate(() => ({ ...seen, heap: performance.memory?.usedJSHeapSize ?? null, inputs: Number(document.querySelector('#scrub').value) }));
  await page.getByRole('link', { name: 'System and methods' }).click({ timeout: 2000 }).catch(async () => { await page.getByRole('button', { name: 'Menu' }).click(); await page.getByRole('link', { name: 'System and methods' }).click(); });
  await page.getByText('Position to view, p95').waitFor();
  const own = (label) => page.locator('dt', { hasText: label }).locator('xpath=following-sibling::dd[1]').innerText();
  const [view, screen] = [parseFloat(await own('Position to view, p95')), parseFloat(await own('View to screen, p95'))];
  await page.close();
  const gaps = got.frames.slice(1).map((t, i) => t - got.frames[i]);
  const total = got.frames.at(-1) - got.frames[0];
  return {
    name, viewport, cpu_slowdown: slowdown, seconds: round(total / 1000), inputs_played: got.inputs, frames_per_s: round((gaps.length / total) * 1000), frame_ms: { p50: round(at(gaps, 0.5)), p95: round(at(gaps, 0.95)), max: round(Math.max(...gaps)) },
    frames_missed: gaps.reduce((n, g) => n + Math.max(0, Math.round(g / (1000 / 60)) - 1), 0), long_tasks: got.tasks.length, longest_task_ms: round(got.tasks.length ? Math.max(...got.tasks) : 0),
    // Events faster than 16 ms are not reported by the browser, so a missing one counts as 16.
    interactions: presses.length + 2, interaction_ms: { p98: round(at([...got.events, ...Array(Math.max(0, presses.length + 2 - got.events.length)).fill(16)], 0.98)) },
    view_age_p95_ms: round(view + screen), position_to_view_p95_ms: view, view_to_screen_p95_ms: screen, most_requests_waiting: got.most, script_heap_bytes: got.heap,
  };
}

const context = await chromium.launch({ args: [`--remote-debugging-port=${PORT}`] });
const result = { browser: `Chromium ${context.version()}`, mode: 'headless, software rendering', lighthouse: null, playback: [] };
for (const plan of [{ name: 'desktop', viewport: { width: 1440, height: 900 }, slowdown: 1, seconds: 10 }, { name: 'phone-sized, processor slowed four times', viewport: { width: 390, height: 844 }, slowdown: 4, seconds: 10 }]) result.playback.push(await playback(context, plan));
result.lighthouse = await lab(PORT);
await context.close();
console.log(JSON.stringify(result));

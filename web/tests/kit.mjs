// What every suite shares: named checks, a page that records its own errors, and the geometry rules.
import * as playwright from 'playwright';

export const SCREENS = ['overview', 'workloads', 'layouts', 'memory', 'race', 'evidence', 'book', 'recovery', 'system'];

export class Suite {
  checks = [];
  async check(name, run) {
    try {
      const value = await run();
      if (value === false) throw new Error('the condition is false');
      this.checks.push({ name, ok: true });
      return value;
    } catch (e) {
      this.checks.push({ name, ok: false, why: String(e.message ?? e).split('\n').slice(0, 6).join(' | ') });
      return undefined;
    }
  }
}

export const launch = (browser) => playwright[browser].launch();

/** `expected` lists console messages that the test provokes itself. */
export async function open(browser, url, options = {}, expected = []) {
  const context = await browser.newContext({ viewport: { width: 1280, height: 900 }, ...options });
  const page = await context.newPage();
  page.setDefaultTimeout(8000);
  page.errors = [];
  const note = (text) => { if (!expected.some((e) => e.test(text))) page.errors.push(text); };
  page.on('pageerror', (e) => note(`exception: ${e.message}`));
  page.on('console', (m) => { if (m.type() === 'error') note(m.text()); });
  if (url) {
    const home = new URL(url).origin;  // 'null' for about:blank
    page.on('request', (r) => { if (/^https?:/.test(r.url()) && new URL(r.url()).origin !== home) page.errors.push(`request to another origin: ${r.url()}`); });
    await page.goto(url);
  }
  return page;
}

/** No request running, nothing marked busy, and two frames drawn since. */
export async function settled(page) {
  await page.waitForFunction(() => !document.querySelector('[aria-busy="true"]') && document.querySelector('h1'), undefined, { timeout: 20000 });
  await page.evaluate(() => document.fonts.ready.then(() => new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r)))));
}

/** Text or controls that leave the page, their own box, or their chart, and controls too small to hit. */
export function geometry() {
  const problems = [];
  const name = (e) => `${e.tagName.toLowerCase()}${e.className && typeof e.className === 'string' ? `.${e.className.split(' ')[0]}` : ''} "${(e.textContent || e.getAttribute('aria-label') || '').trim().slice(0, 40)}"`;
  const shown = (e) => e.checkVisibility({ visibilityProperty: true }) && !e.closest('.hidden, .skip');
  if (document.documentElement.scrollWidth > innerWidth) problems.push(`the page is ${document.documentElement.scrollWidth} px wide in ${innerWidth}`);
  for (const e of document.querySelectorAll('body *')) {
    if (!shown(e)) continue;
    const r = e.getBoundingClientRect();
    if (e instanceof SVGTextElement) {
      const s = e.ownerSVGElement.getBoundingClientRect();
      if (r.left < s.left - 1 || r.right > s.right + 1 || r.top < s.top - 2 || r.bottom > s.bottom + 2) problems.push(`cut by its chart: ${name(e)}`);
      continue;
    }
    if (e.closest('svg, .scroll, .list')) continue;
    if (r.width && (r.right > innerWidth + 1 || r.left < -1)) problems.push(`outside the page: ${name(e)}`);
    if (e.matches('button, a, h1, h2, h3, p, dd, dt, .segments label') && (e.scrollWidth > e.clientWidth + 1 && e.clientWidth > 0)) problems.push(`text wider than its box: ${name(e)}`);
  }
  for (const e of document.querySelectorAll('button, select, nav a, .segments label, input:not([type="radio"]):not([type="range"])')) {
    if (!shown(e)) continue;
    const r = e.getBoundingClientRect();
    if (r.height < 43.5 && !e.closest('.segments')) problems.push(`target ${Math.round(r.height)} px high: ${name(e)}`);
    if (r.width < 43.5) problems.push(`target ${Math.round(r.width)} px wide: ${name(e)}`);
  }
  // Two labels of one chart on top of each other.
  for (const svg of document.querySelectorAll('.chart svg')) {
    const texts = [...svg.querySelectorAll('text')].map((t) => [t, t.getBoundingClientRect()]);
    texts.forEach(([a, p], i) => texts.slice(i + 1).forEach(([b, q]) => {
      if (Math.min(p.right, q.right) - Math.max(p.left, q.left) > 1 && Math.min(p.bottom, q.bottom) - Math.max(p.top, q.top) > 4) problems.push(`labels overlap: ${name(a)} and ${name(b)}`);
    }));
  }
  return [...new Set(problems)].slice(0, 12);
}

export const none = (problems) => { if (problems.length) throw new Error(problems.join('; ')); };
export const equal = (actual, expected, what = 'value') => { if (actual !== expected) throw new Error(`${what} is ${JSON.stringify(actual)}, expected ${JSON.stringify(expected)}`); };

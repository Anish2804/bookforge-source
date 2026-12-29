// Every control does what it says, and the numbers on the page follow.
import { readFileSync } from 'node:fs';
import { SCREENS, equal, none, open, settled } from './kit.mjs';

const text = (page, selector) => page.locator(selector).first().innerText();
const button = (page, name) => page.getByRole('button', { name, exact: true });
const go = async (page, url, hash) => { await page.goto(url + hash); await settled(page); };
/** Share of the packet lanes in one colour of the palette. */
const painted = (page, name) => page.locator('.stage canvas').first().evaluate((c, n) => {
  const [r, g, b] = getComputedStyle(document.documentElement).getPropertyValue(n).match(/[0-9a-f]{2}/gi).map((x) => parseInt(x, 16));
  const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
  let hits = 0;
  for (let i = 0; i < d.length; i += 4) if (d[i] === r && d[i + 1] === g && d[i + 2] === b) ++hits;
  return hits / (d.length / 4);
}, name);
const saved = async (page, name) => {
  const [download] = await Promise.all([page.waitForEvent('download'), page.getByRole('button', { name, exact: true }).first().click()]);
  return readFileSync(await download.path());
};
const position = async (page) => Number(await page.locator('#scrub').inputValue());
const feeds = (page) => page.locator('.feed .state').allInnerTexts();
const moved = async (page, act, until) => { await act(); await page.waitForFunction(until, undefined, { timeout: 8000 }); };
const figure = (page, name) => page.locator('.figures dt', { hasText: name }).locator('xpath=following-sibling::dd[1]').innerText();
/** Share of pixels that differ from the first one, so a blank drawing counts as 0. */
const ink = (page, selector) => page.locator(selector).first().evaluate((c) => {
  const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
  let n = 0;
  for (let i = 0; i < d.length; i += 4) if (d[i] !== d[0] || d[i + 1] !== d[1] || d[i + 2] !== d[2] || d[i + 3] !== d[3]) ++n;
  return n / (d.length / 4);
});

async function recovery(suite, page, url) {
  await go(page, url, '#/overview');
  await suite.check('the demonstration opens just before the loss', async () => {
    equal(await position(page), 108);
    equal((await feeds(page)).join(), 'READY,READY');
    for (const line of ['--s3', '--s1']) if ((await painted(page, line)) < 0.005) throw new Error(`the lanes show no packet in ${line}`);
    equal(await page.getByRole('alert').count(), 0, 'alerts');
  });
  // Without the text for screen readers, which follows with a deliberate delay.
  const stage = () => page.locator('.stage').evaluate((e) => { const c = e.cloneNode(true); c.querySelectorAll('[aria-live]').forEach((x) => x.remove()); return c.textContent; });
  await suite.check('the timeline tells its incident in words', () => page.getByRole('img', { name: /Partition P was not ready from input 109 to 3,557\. Partition Q stayed ready/ }).waitFor());
  const before = await stage();
  await suite.check('one step opens the gap and pauses only the strategies that use it', async () => {
    await moved(page, () => button(page, '+1 input').click(), () => document.querySelector('.feed .state').textContent === 'SUSPECT');
    equal((await feeds(page)).join(), 'SUSPECT,READY');
    equal((await page.locator('.strategies button > span:last-child').allInnerTexts()).join(), '‖ paused,● may act,‖ paused,‖ paused');
    if (!/waits for messages 101 to 104/.test(await text(page, '.stage'))) throw new Error('the missing message is not named');
  });
  await suite.check('stepping back restores the same state', async () => {
    await moved(page, () => button(page, '−1 input').click(), () => document.querySelector('#scrub').value === '108');
    await settled(page);
    equal(await stage(), before, 'the stage');
  });
  await suite.check('the tour reaches the recovery, and the rolling strategy stays paused', async () => {
    await moved(page, () => button(page, 'Go to the recovery').click(), () => document.querySelector('#scrub').value === '3557');
    equal((await feeds(page)).join(), 'READY,READY');
    equal((await page.locator('.strategies button > span:last-child').allInnerTexts()).join(), '● may act,● may act,● may act,‖ paused');
    await page.locator('.strategies button').last().click();
    if (!/trades inside its window were never seen/.test(await text(page, '.aside'))) throw new Error('the reason is missing');
  });
  await suite.check('the rebuilt book equals an undisturbed one', async () => {
    await button(page, 'Compare the books').click();
    await page.getByText(/^Identical after message 3,893/).waitFor();
  });
  await suite.check('line B repairs its own loss without a request', async () => {
    await button(page, 'Record that session').click();
    await page.waitForFunction(() => document.querySelector('.feed .state') && document.querySelector('#scrub').max !== '11524');
    await moved(page, () => button(page, '+1 input').click(), () => document.querySelector('.feed .state').textContent === 'SUSPECT');
    await moved(page, () => button(page, 'Next change').click(), () => document.querySelector('.feed .state').textContent === 'READY');
  });
  await suite.check('playing moves on, pausing stops', async () => {
    await button(page, 'Rewind').click();
    await button(page, 'Play').click();
    await page.waitForFunction(() => Number(document.querySelector('#scrub').value) > 300);
    // Far below what any engine draws, so load does not fail it. Nested grids once took WebKit to two frames per second.
    const frames = await page.evaluate(() => new Promise((done) => {
      const [start, count] = [performance.now(), { n: 0 }];
      const next = () => (++count.n, performance.now() - start < 1000 ? requestAnimationFrame(next) : done(count.n));
      requestAnimationFrame(next);
    }));
    if (frames < 8) throw new Error(`${frames} frames in a second of playback`);
    await button(page, 'Pause').click();
    await page.waitForTimeout(150);
    const at = await position(page);
    await page.waitForTimeout(400);
    equal(await position(page), at, 'the position after pausing');
  });
  await suite.check('playback stops when the reader leaves the screen', async () => {
    await button(page, 'Play').click();
    await page.getByRole('link', { name: 'Order book' }).click();
    await settled(page);
    await page.getByRole('link', { name: 'Overview' }).click();
    await button(page, 'Play').waitFor();
  });

  await go(page, url, '#/recovery');
  await suite.check('the demonstration can be recorded again', async () => {
    await button(page, 'Record this session').click();
    await page.waitForFunction(() => document.querySelector('#scrub')?.max === '11524' && document.querySelector('#scrub').value === '108');
  });
  await suite.check('an incident leads to its moment', async () => {
    await moved(page, () => page.getByRole('region', { name: 'State changes' }).getByRole('button', { name: '3,115' }).click(), () => document.querySelector('.feed .state').textContent === 'REBUILDING');
  });
  await suite.check('the report of the run can be saved', async () => {
    const report = JSON.parse(await saved(page, 'Save the report of this run'));
    if (!(report.policies.dependent_history.alfa_executions.blocked_ns.history_incomplete > 0)) throw new Error('the pause for incomplete history is missing');
  });
  await suite.check('the global rule pauses the unrelated strategy too', async () => {
    const gamma = page.locator('.strategies button').nth(1);
    if (!/may act/.test(await gamma.innerText())) throw new Error('it was paused under the selective rule');
    await page.getByLabel('Pause rule', { exact: true }).selectOption('global');
    if (!/paused/.test(await gamma.innerText())) throw new Error('it may still act');
  });
  await suite.check('the lanes switch to the other partition', async () => {
    await page.getByText('Partition Q', { exact: true }).first().click();
    await page.getByText(/^Partition Q has applied every message/).waitFor();
  });
  await suite.check('the slider works by keyboard', async () => {
    const at = await position(page);
    await page.locator('#scrub').focus();
    await page.keyboard.press('ArrowRight');
    await page.waitForFunction((x) => Number(document.querySelector('#scrub').value) > x, at);
  });
  await suite.check('a loss of my own is recorded and repaired', async () => {
    await page.getByLabel('Disturbance').selectOption('custom');
    await page.getByLabel('First lost message').fill('500');
    await button(page, 'Record this session').click();
    await page.getByRole('cell', { name: 'a message is missing' }).first().waitFor();
    await page.waitForFunction(() => [...document.querySelectorAll('td.num')].some((x) => x.textContent === '500'));
  });
  await suite.check('an impossible loss is refused with a reason', async () => {
    await page.getByLabel('First lost message').fill('12404');
    await page.getByText(/^Partition P publishes 12,404 messages/).waitFor();
    equal(await button(page, 'Record this session').isDisabled(), true, 'the button');
  });
}

async function sessions(suite, page, url) {
  await go(page, url, '#/workloads');
  await suite.check('another session changes every figure', async () => {
    const live = await figure(page, 'Live orders');
    const mix = await text(page, '.track');
    await page.getByLabel('Session', { exact: true }).and(page.locator('select')).selectOption('cancel_storm');
    await page.waitForFunction((x) => { const d = [...document.querySelectorAll('.figures dt')].find((e) => e.textContent === 'Live orders'); return d && !d.parentElement.textContent.includes(x); }, live);
    await page.waitForFunction((x) => document.querySelector('.track') && document.querySelector('.track').innerText !== x, mix);
  });
  await suite.check('a wrong seed is refused, and the last one stays', async () => {
    const live = await figure(page, 'Live orders');
    const seed = page.getByLabel('Seed');
    await seed.fill('-5');
    await page.getByText(/^Enter a whole number from/).waitFor();
    equal(await seed.getAttribute('aria-invalid'), 'true');
    equal(await figure(page, 'Live orders'), live);
    await seed.fill('7');
    equal(await seed.getAttribute('aria-invalid'), 'false');
  });
  await suite.check('a reserved workload cannot be explored', async () => {
    const options = await page.getByLabel('Session', { exact: true }).and(page.locator('select')).locator('option').allInnerTexts();
    if (options.some((o) => /replace heavy|large working set|execution heavy|empty transitions/i.test(o))) throw new Error(options.join());
  });
  await page.getByLabel('Session', { exact: true }).and(page.locator('select')).selectOption('demonstration');
  await settled(page);
  await suite.check('the events can be downloaded, with the native command for the same bytes', async () => {
    const file = await saved(page, 'Download the events');
    equal(file.subarray(0, 8).toString(), 'BFEV0001', 'the file signature');
    if (!/bf_gen --out demonstration-s7\.bfev --seed 7 --events 6000 live=200/.test(await text(page, '.aside'))) throw new Error(await text(page, '.aside'));
  });

  await go(page, url, '#/layouts');
  await suite.check('a changed choice selects another layout and its memory', async () => {
    const [title, memory] = [await text(page, '#axes'), await text(page, '.rows')];
    await page.getByRole('radiogroup', { name: 'Order id index' }).getByText('Hash table').click();
    await page.waitForFunction((t) => document.querySelector('#axes').textContent !== t, title);
    if ((await text(page, '.rows')) === memory) throw new Error('the memory estimate did not change');
  });
  await suite.check('an impossible combination says why', async () => {
    await page.getByRole('radiogroup', { name: 'Price levels' }).getByText('Sorted').click();
    await page.getByText('This combination cannot work').waitFor();
    await page.getByRole('radiogroup', { name: 'Finding the next best' }).getByText('Scan').click();
    await page.getByText('Eligible for this session', { exact: true }).waitFor();
  });
  await suite.check('the check runs the layout against the reference', async () => {
    await button(page, 'Run and check it here').click();
    await page.getByText(/^Correct: every outcome and the final book match/).waitFor();
  });
  await suite.check('a layout this browser cannot run is not offered', async () => {
    await page.getByRole('radiogroup', { name: 'Memory pages' }).getByText('2 MiB').click();
    await page.getByText('This browser cannot run this layout').waitFor();
  });

  await go(page, url, '#/memory?layout=L199');
  for (const kind of ['add', 'cancel']) {
    await suite.check(`the next ${kind} shows changed bytes`, async () => {
      await button(page, `Next ${kind}`).click();
      const says = { add: /^Add /, cancel: /^Cancel / }[kind];
      await page.getByRole('heading', { name: says }).waitFor();
      if (Number((await figure(page, 'Fields changed')).split('\n')[0]) < 2) throw new Error('fewer than two fields changed');
    });
  }
  await suite.check('a cache line can be opened', async () => {
    const line = page.getByRole('button', { name: /line [\d,]+$/ }).last();
    const number = (await line.innerText()).match(/[\d,]+$/)[0];
    await line.click();
    await page.getByText(new RegExp(`^Line ${number}: bytes`)).waitFor();
  });
  await suite.check('the event is the same in the order book', async () => {
    const event = await text(page, 'main h2');
    await button(page, 'See the book after this event').click();
    await settled(page);
    await page.waitForFunction((x) => document.querySelector('main p strong')?.textContent === x, event);
  });
  await suite.check('a level opens its queue, and an order its origin', async () => {
    await page.locator('.ladder button').nth(14).click();
    const price = await page.locator('.ladder button').nth(14).innerText();
    await page.getByRole('heading', { name: `Queue at bid ${price}` }).waitFor();
    await page.locator('.queue button').first().click();
    await page.getByRole('button', { name: /^Go to event/ }).waitFor();
  });
  await suite.check('the best price is said to change exactly when it does', async () => {
    const best = () => page.locator('.spread').innerText();
    let changed = 0;
    for (let i = 0, before = await best(); i < 24; ++i) {
      const event = await text(page, 'main p strong');
      await button(page, 'Next event').click();
      await page.waitForFunction((x) => document.querySelector('main p strong')?.textContent !== x, event);
      const [said, now] = [(await text(page, 'main p:has(> strong)')).includes('the best price changed'), await best()];
      if (said !== (now !== before)) throw new Error(`${await text(page, 'main p strong')}: said ${said}, best went from ${before} to ${now}`);
      changed += said;
      before = now;
    }
    if (changed === 0 || changed === 24) throw new Error(`${changed} of 24 events changed the best price, so nothing was told apart`);
  });
  await suite.check('the event list seeks', async () => {
    const row = page.locator('.list button').nth(5);
    const what = (await row.innerText()).replace(/^[\d,]+\s*/, '');
    await row.click();
    await page.waitForFunction((x) => document.querySelector('main p strong')?.textContent === x, what);
  });
  await suite.check('the depth history zooms and is drawn', async () => {
    const shown = page.getByText(/events shown$/);
    const wide = await shown.innerText();
    await button(page, 'Zoom in').click();
    await page.waitForFunction((x) => ![...document.querySelectorAll('span')].some((s) => s.textContent === x), wide);
    if ((await ink(page, '.chart canvas')) < 0.2) throw new Error('the drawing is empty');
  });
}

async function race(suite, page, url) {
  await go(page, url, '#/race?mode=explore&session=demonstration');
  await suite.check('a browser race stops, resumes and finishes', async () => {
    await button(page, 'Start').click();
    await page.waitForFunction(() => /[1-5] of 5/.test(document.querySelector('tbody').textContent));
    await button(page, 'Stop').click();
    const resume = page.getByRole('button', { name: /^(Resume after \d+ of 40|Finished)$/ });
    await resume.waitFor();
    if (await resume.isEnabled()) await resume.click();
    await button(page, 'Finished').waitFor({ timeout: 60000 });
    equal(await page.getByText('5 of 5').count(), 8, 'finished layouts');
  });
  await go(page, url, '#/race?mode=native');
  await suite.check('the replayed race narrows the field', async () => {
    const alive = () => page.locator('.chart').first().locator('svg[tabindex] circle[r="5"]').count();
    const counts = [];
    for (const stage of [/^Screened/, /^Semifinal/, /^Final /, /^Winner/]) {
      await page.getByRole('radiogroup', { name: 'Stage' }).getByText(stage).click();
      counts.push(await alive());
    }
    if (!(counts[0] > counts[1] && counts[1] > counts[2] && counts[2] > counts[3] && counts[3] === 1)) throw new Error(counts.join());
  });
  await suite.check('the chart reads out by keyboard, and Enter chooses', async () => {
    const chart = page.locator('.chart svg[tabindex]').first();
    await chart.focus();
    await page.keyboard.press('ArrowRight');
    const id = (await text(page, '.readout')).match(/^L\d+/)[0];
    await page.keyboard.press('Enter');
    await page.locator('.aside h3', { hasText: id }).waitFor();
  });

  await go(page, url, '#/evidence?mode=native');
  await suite.check('goals, books and shapes change the evidence', async () => {
    const title = () => page.locator('[aria-labelledby="holdout"] h3').first().innerText();
    const first = await title();
    await page.locator('[aria-labelledby="holdout"]').getByText('p99', { exact: true }).click();
    if ((await title()) === first) throw new Error('the goal changed nothing');
    await page.getByLabel('Baseline', { exact: true }).selectOption('B0');
    await page.getByRole('heading', { name: 'B2 is faster than B0 at p99' }).waitFor();
    await page.getByText('Share slower than').click();
    await page.getByRole('img', { name: /^Share of updates slower/ }).waitFor();
  });
  await suite.check('a chart opens as a table', async () => {
    const toggle = page.getByRole('button', { name: 'Show as a table' }).first();
    await toggle.click();
    equal(await page.getByRole('region', { name: /, table$/ }).first().locator('tbody tr').count(), 10, 'rows');
    const csv = (await saved(page, 'Save as CSV')).toString().trim().split('\n');
    equal(csv.length, 11, 'lines of the CSV file');
    if (!csv[0].startsWith('Workload,Known kind,Layout')) throw new Error(csv[0]);
  });
  await suite.check('every published file can be fetched', async () => {
    const links = await page.locator('[aria-labelledby="files"] a').evaluateAll((all) => all.map((a) => a.href));
    equal(links.length, 8);
    for (const l of links) { const r = await page.request.get(l); if (!r.ok() || (await r.body()).length < 20) throw new Error(`${l}: ${r.status()}`); }
  });
}

async function shell(suite, page, url) {
  await go(page, url, '#/overview');
  await suite.check('each screen has its address and title, and receives focus', async () => {
    for (const [i, s] of SCREENS.entries()) {
      const link = page.locator('#screens a').nth(i);
      await link.click();
      await settled(page);
      const now = await page.evaluate(() => [location.hash, document.title, document.activeElement.id]);
      if (!now[0].startsWith(`#/${s}`)) throw new Error(now[0]);
      if (s !== 'overview' && now[1] !== `${await link.innerText()}, BookForge`) throw new Error(now[1]);
      if (i > 0) equal(now[2], 'main', 'the focused element');
    }
  });
  await suite.check('the browser history works', async () => {
    await page.goBack();
    await page.waitForFunction(() => location.hash.startsWith('#/evidence') && document.querySelector('h1')?.textContent.startsWith('Evidence'));
  });
  await suite.check('the theme is remembered', async () => {
    const paper = () => page.evaluate(() => getComputedStyle(document.documentElement).backgroundColor);
    await page.getByLabel('Theme').selectOption('dark');
    const dark = await paper();
    await page.getByLabel('Theme').selectOption('light');
    const light = await paper();
    if (dark === light) throw new Error('both themes look the same');
    await page.reload();
    await settled(page);
    equal(await paper(), light, 'the background after a reload');
    await page.getByLabel('Theme').selectOption('system');
  });
  await suite.check('without a service, the live mode is not offered and says why', async () => {
    equal(await page.getByText('Live local engine', { exact: true }).count(), 0);
    await go(page, url, '#/system');
    await page.getByText('No live engine on this site').waitFor();
  });
}

async function keyboard(suite, page, url, name) {
  const tab = name === 'webkit' ? 'Alt+Tab' : 'Tab'; // WebKit reaches links only with Alt, as Safari does by default
  await page.goto('about:blank');
  await go(page, url, '#/overview');
  await suite.check('the first stop skips to the content', async () => {
    await page.keyboard.press(tab);
    equal(await page.evaluate(() => document.activeElement.textContent), 'Skip to the content');
    await page.keyboard.press('Enter');
    equal(await page.evaluate(() => document.activeElement.id), 'main');
  });
  await suite.check('every stop is visible, marked and in reading order', async () => {
    await page.reload();
    await settled(page);
    const seen = [];
    for (let i = 0; i < 80; ++i) {
      await page.keyboard.press(tab);
      const look = () => page.evaluate(() => {
        const e = document.activeElement;
        if (!e || e === document.body) return null;
        const box = (e.matches('.segments input') ? e.parentElement : e);
        const r = box.getBoundingClientRect();
        const style = getComputedStyle(box);
        const top = document.elementFromPoint(r.left + r.width / 2, r.top + Math.min(r.height / 2, 20));
        return { what: (e.getAttribute('aria-label') ?? e.innerText ?? e.id).slice(0, 30), id: [...document.querySelectorAll('*')].indexOf(e), marked: parseFloat(style.outlineWidth) >= 2 && style.outlineStyle !== 'none', visible: r.bottom > 0 && r.top < innerHeight && !!top && (box.contains(top) || top.contains(box)) };
      });
      let stop = await look();
      // Scrolling to the focused element may finish some frames after the key press.
      for (let wait = 0; stop && !stop.visible && wait < 20; ++wait) { await page.waitForTimeout(50); stop = await look(); }
      if (!stop || seen.some((s) => s.id === stop.id)) break;
      seen.push(stop);
    }
    if (seen.length < 25) throw new Error(`only ${seen.length} stops: ${seen.map((s) => s.what).join(', ')}`);
    none(seen.filter((s) => !s.marked).map((s) => `no focus mark: ${s.what}`));
    none(seen.filter((s) => !s.visible).map((s) => `hidden while focused: ${s.what}`));
    none(seen.filter((s, i) => i > 0 && s.id < seen[i - 1].id).map((s) => `out of order: ${s.what}`));
  });
}

async function narrow(suite, browser, url) {
  const page = await open(browser, url, { viewport: { width: 360, height: 740 }, hasTouch: true });
  await settled(page);
  await suite.check('the menu opens, leads on and closes', async () => {
    equal(await page.locator('#screens').isVisible(), false);
    await button(page, 'Menu').click();
    await page.getByRole('link', { name: 'Recovery' }).click();
    await page.getByRole('heading', { name: 'Recovery and time travel' }).waitFor();
    equal(await page.locator('#screens').isVisible(), false);
  });
  await suite.check('details open as a drawer', async () => {
    equal(await page.locator('#details').isVisible(), false);
    await page.getByRole('button', { name: 'Details of the selection' }).click();
    await page.locator('#details h3').waitFor();
  });
  await page.context().close();
}

export default async function flows(suite, browser, { url, name, group }) {
  const groups = { recovery, sessions, race, shell, keyboard };
  if (group === 'narrow') return narrow(suite, browser, url);
  const page = await open(browser, null);
  await groups[group](suite, page, url, name);
  await suite.check(`no errors: ${group}`, () => none(page.errors));
}

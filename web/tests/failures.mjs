// Each way the page can be let down: it says what happened, names a next step, and keeps the rest working.
import { equal, none, open, settled } from './kit.mjs';

const alert = async (page, pattern) => {
  const box = page.getByRole('alert').filter({ hasText: pattern }).first();
  await box.waitFor();
  const says = await box.innerText();
  if (!/Reason: .{12,}/.test(says)) throw new Error(`no reason: ${says}`);
  if (says.replace(/Reason: [^.]*\./, '').replace(/Code .*/, '').trim().length < 30) throw new Error(`no next step: ${says}`);
  return box;
};
const LOADING = [/Failed to load resource/, /module script/, /error loading dynamically imported/i, /Importing a module/, /access control/, /NS_ERROR/, /Worker/, /net::/, /could not be fetched/i, /dynamically imported module/, /due to/, /wasm/, /falling back/, /Aborted\(/, /^JSHandle/];

export default async function failures(suite, browser, { url, archive, name }) {
  const visit = async (what, run, options = {}, expected = []) => {
    const page = await open(browser, null, options, expected);
    await suite.check(what, () => run(page));
    await suite.check(`no unexpected error: ${what}`, () => none(page.errors));
    await page.context().close();
  };

  await visit('an engine that cannot load is reported, and starts later', async (page) => {
    await page.route('**/bookforge.wasm', (r) => r.abort());
    await page.goto(url);
    await alert(page, /engine|recording/i);
    await page.getByText('What the measurements say').waitFor();
    await page.unroute('**/bookforge.wasm');
    await page.getByRole('button', { name: 'Start the engine again' }).last().click();
    await page.waitForFunction(() => document.querySelector('#scrub')?.value === '108');
  }, {}, LOADING);

  await visit('files of two builds are refused', async (page) => {
    await page.route('**/engine/worker.mjs', async (r) => {
      const answer = await r.fetch();
      await r.fulfill({ response: answer, body: (await answer.text()).replace('api !== API', 'true') });
    });
    await page.goto(url);
    const box = await alert(page, /version/);
    if (!/two builds/.test(await box.innerText())) throw new Error(await box.innerText());
  }, {}, LOADING);

  await visit('a crashed worker is reported, and the page recovers', async (page) => {
    await page.addInitScript(() => {
      const Real = globalThis.Worker;
      globalThis.Worker = class extends Real { constructor(...a) { super(...a); globalThis.lastWorker = this; } };
    });
    await page.goto(url);
    await settled(page);
    await page.evaluate(() => { globalThis.lastWorker.dispatchEvent(new ErrorEvent('error', { message: 'out of memory' })); });
    await page.getByRole('button', { name: '+1 input', exact: true }).click();
    await alert(page, /out of memory/);
    await page.getByRole('button', { name: /again$/ }).first().click();
    await page.waitForFunction(() => !document.querySelector('[role="alert"]') && document.querySelector('#scrub')?.value === '108');
    await page.getByRole('link', { name: 'Order book' }).click();
    await page.locator('.ladder').waitFor();
  }, {}, LOADING);

  await visit('offline, what is loaded keeps working and the rest says so', async (page) => {
    await page.goto(url);
    await settled(page);
    await page.context().setOffline(true);
    await page.getByRole('button', { name: '+1 input', exact: true }).click();
    await page.waitForFunction(() => document.querySelector('.feed .state').textContent === 'SUSPECT');
    await page.getByRole('link', { name: 'Evidence lab' }).click();
    await alert(page, /could not be fetched|not reachable/);
    await page.context().setOffline(false);
    await page.getByRole('button', { name: /Reload|Try again/ }).first().click();
    await page.getByRole('heading', { name: 'The frozen selection on sessions it never saw' }).waitFor();
  }, {}, LOADING);

  await visit('results of an unknown schema are not shown', async (page) => {
    await page.route('**/evidence/race.json', async (r) => {
      const answer = await r.fetch();
      await r.fulfill({ response: answer, json: { ...(await answer.json()), schema: 'bf.web.v2' } });
    });
    await page.goto(`${url}#/race?mode=native`);
    await alert(page, /bf\.web\.v2/);
    equal(await page.locator('.chart').count(), 0, 'charts');
  });
  await visit('missing results are unavailable, not zero', async (page) => {
    await page.route('**/evidence/runs.json', (r) => r.fulfill({ status: 404, body: 'gone' }));
    await page.goto(`${url}#/evidence?mode=native`);
    await alert(page, /missing from this site/);
    await page.getByRole('heading', { name: 'The frozen selection on sessions it never saw' }).waitFor();
  }, {}, LOADING);
  await visit('damaged results are refused', async (page) => {
    await page.route('**/evidence/summary.json', (r) => r.fulfill({ status: 200, body: '{"schema": "bf.w' }));
    await page.goto(url);
    await alert(page, /damaged/);
  });

  const { readFileSync } = await import('node:fs');
  const good = readFileSync(archive);
  const bad = Buffer.from(good);
  bad[Math.floor(bad.length / 2)] ^= 0xff;
  await visit('a damaged recording is refused, the previous one stays, and a sound one opens', async (page) => {
    await page.goto(`${url}#/recovery`);
    await settled(page);
    const file = page.locator('input[type="file"]');
    for (const [what, buffer] of [['one changed byte', bad], ['half a file', good.subarray(0, good.length / 2)], ['an empty file', Buffer.alloc(0)], ['a text file', Buffer.from('price,quantity\n1,2\n')]]) {
      await file.setInputFiles({ name: 'session.bfa', mimeType: 'application/octet-stream', buffer });
      await alert(page, /The file was not opened/).catch((e) => { throw new Error(`${what}: ${e.message}`); });
      equal(await page.locator('#scrub').inputValue(), '108', `the position after ${what}`);
    }
    await file.setInputFiles({ name: 'session.bfa', mimeType: 'application/octet-stream', buffer: good });
    await page.getByText(/^Imported recording/).waitFor();
    equal(await page.getByRole('alert').count(), 0, 'alerts');
    await page.getByRole('button', { name: 'Next change' }).click();
    await page.waitForFunction(() => Number(document.querySelector('#scrub').value) > 0);
    await page.getByText('Pause times are unavailable for an imported recording').waitFor();
  });

  await visit('without a drawing surface, the text still tells the state', async (page) => {
    await page.addInitScript(() => { HTMLCanvasElement.prototype.getContext = () => null; });
    await page.goto(url);
    await settled(page);
    await page.getByRole('button', { name: '+1 input', exact: true }).click();
    await page.getByText(/^Partition P waits for messages 101 to 104/).waitFor();
  });
  await visit('blocked storage changes nothing but the memory of the theme', async (page) => {
    await page.addInitScript(() => { Object.defineProperty(globalThis, 'localStorage', { get() { throw new DOMException('denied', 'SecurityError'); } }); });
    await page.goto(url);
    await settled(page);
    await page.getByLabel('Theme').selectOption('light');
    equal(await page.evaluate(() => document.documentElement.dataset.theme), 'light');
  });
  await visit('a wrong address falls back to something useful', async (page) => {
    await page.goto(`${url}#/nowhere?mode=nonsense&seed=1e99&layout=%22%3E%3Cscript%3E&at=-4&session=replace_heavy`);
    await settled(page);
    await page.getByRole('heading', { level: 1 }).waitFor();
    await page.goto(`${url}#/book?seed=abc&at=99999999&session=replace_heavy`);
    await settled(page);
    await page.locator('.ladder').waitFor();
    equal(await page.getByLabel('Session', { exact: true }).and(page.locator('select')).inputValue(), 'demonstration');
  });

  await visit('loading is announced while a slow site answers', async (page) => {
    await page.route('**/evidence/summary.json', async (r) => { await new Promise((ok) => setTimeout(ok, 900)); await r.continue(); });
    await page.goto(url);
    await page.locator('[aria-busy="true"]').first().waitFor();
    await page.getByRole('heading', { level: 1 }).waitFor();
    await settled(page);
  });
  await visit('only the newest of many quick moves is shown', async (page) => {
    await page.goto(url);
    await settled(page);
    await page.locator('#scrub').evaluate((e) => {
      const set = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set;
      for (let i = 1; i <= 200; ++i) { set.call(e, String(i * 40)); e.dispatchEvent(new Event('input', { bubbles: true })); }
    });
    await page.waitForFunction(() => document.querySelector('#scrub').value === '8000');
    await page.waitForTimeout(300);
    equal(await page.locator('#scrub').inputValue(), '8000');
  });
  await visit('a superseded session never replaces the newer one', async (page) => {
    await page.goto(`${url}#/book`);
    await settled(page);
    const session = page.getByLabel('Session', { exact: true }).and(page.locator('select'));
    const orders = () => page.locator('.aside dd').first().innerText();
    const wanted = await orders();
    for (const s of ['distant', 'balanced', 'narrow', 'demonstration']) await session.selectOption(s);
    await settled(page);
    await page.waitForTimeout(500);
    equal(await orders(), wanted, 'live orders');
  });

  await visit('motion stops when the system asks for it', async (page) => {
    await page.goto(url);
    await settled(page);
    const moving = await page.evaluate(() => [...document.querySelectorAll('*')].filter((e) => { const s = getComputedStyle(e); return parseFloat(s.transitionDuration) > 0 || (s.animationName !== 'none' && parseFloat(s.animationDuration) > 0); }).length);
    equal(moving, 0, 'moving elements');
  }, { reducedMotion: 'reduce' });
  if (name !== 'webkit') {
    await visit('chosen items stay marked in forced colours', async (page) => {
      await page.goto(url);
      await settled(page);
      const width = await page.locator('.segments label:has(:checked)').first().evaluate((e) => parseFloat(getComputedStyle(e).outlineWidth));
      if (!(width >= 2)) throw new Error(`the outline is ${width} px`);
    }, { forcedColors: 'active' });
  }

  await visit('the page talks only to its own site, and foreign code cannot run', async (page) => {
    const origins = new Set();
    page.on('request', (r) => { if (/^http/.test(r.url())) origins.add(new URL(r.url()).origin); });
    const answer = await page.goto(url);
    await settled(page);
    equal([...origins].join(), new URL(url).origin, 'the contacted sites');
    const policy = answer.headers()['content-security-policy'] ?? '';
    if (!/default-src 'none'/.test(policy) || /unsafe-inline|'unsafe-eval'/.test(policy)) throw new Error(policy);
    const ran = await page.evaluate(async () => {
      const s = document.createElement('script');
      s.textContent = 'globalThis.foreign = true';
      document.head.append(s);
      const sent = await fetch('https://example.invalid/').then(() => true, () => false);
      return globalThis.foreign === true || sent;
    });
    equal(ran, false, 'foreign code');
  }, {}, [/Content.Security.Policy/i, /Refused to/, /violates/, /example\.invalid/, /blocked/i]);
}

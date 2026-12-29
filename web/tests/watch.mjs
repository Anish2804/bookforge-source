// Holds the page in one state while the native benchmark runs. Reads one state per line, answers with one JSON line.
import { readFileSync } from 'node:fs';
import { createInterface } from 'node:readline';
import { launch, open, settled } from './kit.mjs';

// `watching` signs in to a running service with the token from its private file, which never reaches a command line.
const { url, settle_ms: settle, session_file: session } = JSON.parse(process.argv[2]);
let browser = null;
let page = null;

async function enter(state) {
  if (state !== 'off') browser = await launch('chromium');
  if (state === 'blank') page = await open(browser, 'about:blank');
  if (state === 'paused' || state === 'playing') {
    page = await open(browser, `${url}#/recovery`);
    await settled(page);
  }
  if (state === 'playing') await page.getByRole('button', { name: 'Play', exact: true }).click();
  if (state === 'watching') {
    page = await open(browser, `${url}/#/system`);
    await page.getByLabel('Session token').fill(JSON.parse(readFileSync(session, 'utf8')).token);
    await page.getByRole('button', { name: 'Connect', exact: true }).click();
    await page.getByRole('button', { name: 'Watch the running engine' }).click();
    await page.getByRole('button', { name: 'Stop watching' }).scrollIntoViewIfNeeded();
  }
  await new Promise((r) => setTimeout(r, settle));
  return { state };
}
/** Waits until the page shows the end of a run, and says what it shows. */
async function shown(next) {
  const seen = () => page.evaluate(() => ({ next: Number((document.querySelector('#live-next')?.textContent ?? '').replaceAll(',', '')), ended: document.body.innerText.includes('■ Ended') }));
  for (let i = 0; i < 100; ++i) {
    const now = await seen();
    if (now.ended && now.next === next) break;
    await new Promise((r) => setTimeout(r, 20));
  }
  return seen();
}
async function leave() {
  const seen = page && (await page.evaluate(() => ({ position: Number(document.querySelector('#scrub')?.value ?? 0), playing: [...document.querySelectorAll('button')].some((b) => b.textContent === 'Pause') })));
  await browser?.close();
  browser = page = null;
  return seen ?? {};
}

for await (const line of createInterface({ input: process.stdin })) console.log(JSON.stringify(line === 'leave' ? await leave() : line.startsWith('shown ') ? await shown(Number(line.slice(6))) : await enter(line)));

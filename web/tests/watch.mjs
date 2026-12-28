// Holds the page in one state while the native benchmark runs. Reads one state per line, answers with one JSON line.
import { createInterface } from 'node:readline';
import { launch, open, settled } from './kit.mjs';

const { url, settle_ms: settle } = JSON.parse(process.argv[2]);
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
  await new Promise((r) => setTimeout(r, settle));
  return { state };
}
async function leave() {
  const seen = page && (await page.evaluate(() => ({ position: Number(document.querySelector('#scrub')?.value ?? 0), playing: [...document.querySelectorAll('button')].some((b) => b.textContent === 'Pause') })));
  await browser?.close();
  browser = page = null;
  return seen ?? {};
}

for await (const line of createInterface({ input: process.stdin })) console.log(JSON.stringify(line === 'leave' ? await leave() : await enter(line)));

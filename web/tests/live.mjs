// The page served by the real local service: sign-in, jobs, a streamed native run, and a lost connection.
import { spawn } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { equal, none, open, settled } from './kit.mjs';

function serve(command, port) {
  const child = spawn(command[0], [...command.slice(1), '--port', String(port)], { stdio: ['ignore', 'pipe', 'ignore'] });
  return new Promise((resolve, reject) => {
    child.once('exit', (code) => reject(new Error(`the service ended with ${code}`)));
    child.stdout.once('data', async (d) => {
      const { url, session_file } = JSON.parse(d.toString());
      while (!(await fetch(url).catch(() => null))) await new Promise((r) => setTimeout(r, 50));
      resolve({ child, url, session_file });
    });
  });
}
const ended = (child) => (child.exitCode === null && child.signalCode === null ? new Promise((r) => child.once('exit', r)) : Promise.resolve());

export default async function live(suite, browser, { command }) {
  let service = await serve(command, 0);
  const port = Number(new URL(service.url).port);
  const token = () => JSON.parse(readFileSync(service.session_file, 'utf8')).token;
  const page = await open(browser, `${service.url}/`, {}, [/Failed to load resource/, /WebSocket/, /ERR_CONNECTION/, /access control/, /NetworkError/, /EventSource/, /can.t establish a connection/, /connection.*(lost|interrupted)/i]);
  // An address never carries the live mode, because it cannot promise a connection.
  const visit = async (screen) => {
    await page.goto(`${service.url}/#/${screen}`);
    await page.getByText('Live local engine', { exact: true }).click();
  };
  const button = (name) => page.getByRole('button', { name, exact: true });
  try {
    await suite.check('the page works from the service, and does not offer the live mode before sign-in', async () => {
      await settled(page);
      equal(await page.getByText('Live local engine', { exact: true }).count(), 0);
    });
    await suite.check('a wrong token is refused', async () => {
      await page.goto(`${service.url}/#/system`);
      await page.getByLabel('Session token').fill('not-the-token');
      await button('Connect').click();
      await page.getByRole('alert').filter({ hasText: 'Not connected. Reason:' }).waitFor();
      equal(await page.getByLabel('Session token').inputValue(), '', 'the field');
    });
    await suite.check('the right token connects and opens the live mode', async () => {
      await page.getByLabel('Session token').fill(token());
      await button('Connect').click();
      await page.getByText('● Connected').waitFor();
      equal(await page.getByRole('radio', { name: 'Live local engine' }).isChecked(), true);
      const kept = await page.evaluate(() => JSON.stringify([{ ...localStorage }, { ...sessionStorage }, document.cookie, location.href]));
      if (kept.includes(token())) throw new Error('the token is readable by scripts');
    });
    await suite.check('a reload keeps the session', async () => {
      await page.reload();
      await page.getByText('● Connected').waitFor();
    });
    await suite.check('a native recovery runs to its end', async () => {
      await visit('recovery');
      await button('Start').click();
      await page.getByText('● finished').first().waitFor({ timeout: 60000 });
    });
    await suite.check('its metrics can be read', async () => {
      await page.getByRole('button', { name: /^Results of/ }).first().click();
      await page.getByRole('region', { name: 'Metrics of the runs' }).locator('tbody tr').first().waitFor();
    });
    await suite.check('its live view plays, pauses and rewinds', async () => {
      await page.reload();
      await visit('recovery');
      await button('Open its live view').click();
      await page.getByText(/^Native recording, input 0 of/).waitFor();
      await button('Play at 1%').click();
      await page.waitForFunction(() => { const m = document.body.innerText.match(/Native recording, input ([\d,]+) of/); return m && Number(m[1].replaceAll(',', '')) > 50; });
      const view = page.getByRole('region', { name: 'Native recovery runs' });
      await view.getByRole('button', { name: 'Pause' }).click();
      await view.getByRole('button', { name: 'Rewind' }).click();
      await page.getByText(/^Native recording, input 0 of/).waitFor();
    });
    await suite.check('a layout measurement can be stopped and repeated, or says why it cannot run', async () => {
      await visit('race');
      const measure = page.getByRole('button', { name: /^Measure L\d+/ });
      await measure.waitFor();
      if (await measure.isDisabled()) return page.getByText('Not available now').waitFor();
      await measure.click();
      await button('Stop').click();
      await button('Run again').waitFor({ timeout: 20000 });
      await button('Run again').click();
      await button('Stop').click();
      return page.waitForFunction(() => document.querySelectorAll('.rows li').length >= 2);
    });
    await suite.check('a running engine can be watched to its end', async () => {
      await visit('system');
      await button('Watch the running engine').click();
      await page.getByText('Waiting for an engine').waitFor();
      const engine = spawn(command[0], [command[1], 'watch', '--session-file', service.session_file, '--seconds', '10', '--rate', '100000'], { stdio: 'ignore' });
      const done = new Promise((r) => engine.once('exit', r));
      await page.getByText('● Running').waitFor({ timeout: 30000 });
      const at = () => page.locator('#live-next').textContent().then((t) => Number(t.replaceAll(',', '')));
      const first = await at();
      await page.waitForFunction((n) => Number(document.querySelector('#live-next').textContent.replaceAll(',', '')) > n, first);
      equal(await done, 0);
      await page.getByText('■ Ended').waitFor();
      await button('Stop watching').click();
      await button('Watch the running engine').waitFor();
    });
    await suite.check('a lost service is reported, and a new one is found again', async () => {
      await visit('recovery');
      await button('Open its live view').click();
      await page.getByText(/^Native recording, input/).waitFor();
      const gone = ended(service.child);
      service.child.kill('SIGTERM');
      await gone;
      await page.getByRole('alert').filter({ hasText: 'The view stopped' }).waitFor({ timeout: 15000 });
      await button('Start').click();
      await page.getByRole('alert').filter({ hasText: /The live engine stopped answering|The job was not started/ }).first().waitFor();
      service = await serve(command, port);
      await page.goto(`${service.url}/#/system`);
      await page.reload();
      await page.getByLabel('Session token').fill(token());
      await button('Connect').click();
      await page.getByText('● Connected').waitFor();
      await visit('recovery');
      await page.getByText('● finished').first().waitFor();
    });
    await suite.check('no errors: live', () => none(page.errors));
  } finally {
    const gone = ended(service.child);
    service.child.kill('SIGTERM');
    await gone;
  }
}

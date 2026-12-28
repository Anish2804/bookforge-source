// node run.mjs '{"browser":"chromium","suite":"flows","url":"http://127.0.0.1:8734/"}' prints one JSON result.
import { Suite, launch } from './kit.mjs';

const plan = JSON.parse(process.argv[2]);
const suite = new Suite();
const browser = await launch(plan.browser);
let detail;
try {
  const { default: run } = await import(`./${plan.suite}.mjs`);
  detail = await run(suite, browser, { name: plan.browser, part: 0, parts: 1, ...plan });
} catch (e) {
  suite.checks.push({ name: 'the suite ran to its end', ok: false, why: String(e.stack ?? e).slice(0, 800) });
}
const version = browser.version();
await browser.close();
const failed = suite.checks.filter((c) => !c.ok);
console.log(JSON.stringify({ browser: plan.browser, version, suite: plan.suite, part: plan.part ?? 0, passed: suite.checks.length - failed.length, failed, names: suite.checks.map((c) => c.name), detail }));

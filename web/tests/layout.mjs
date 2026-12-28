// Every screen, in every mode that changes it, at every width: geometry, structure, and axe rules.
import { readFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { SCREENS, geometry, none, open, settled } from './kit.mjs';

const AXE = readFileSync(createRequire(import.meta.url).resolve('axe-core/axe.min.js'), 'utf8');
// 640 and 320 CSS px are what 1280 px become at 200% and 400% zoom.
const VIEWPORTS = [[320, 640], [360, 800], [390, 844], [640, 450], [768, 1024], [1280, 800], [1440, 900]];

async function axe(page) {
  await page.evaluate(AXE);
  return page.evaluate(async () => {
    const r = await globalThis.axe.run(document, { runOnly: ['wcag2a', 'wcag2aa', 'wcag21a', 'wcag21aa', 'wcag22aa', 'best-practice'] });
    return { violations: r.violations.map((v) => ({ id: v.id, impact: v.impact, nodes: v.nodes.slice(0, 3).map((n) => `${n.target.join(' ')}: ${n.failureSummary?.split('\n')[1] ?? ''}`) })), incomplete: r.incomplete.map((v) => `${v.id} (${v.nodes.length})`), passes: r.passes.length };
  });
}

export default async function layout(suite, browser, { url, name, shots, part, parts }) {
  const audit = { rules_passed: 0, needs_review: new Set() };
  // axe injects its own script, which the page's policy rightly refuses; the policy itself is tested in the failure suite.
  const mine = VIEWPORTS.filter((_, i) => i % parts === part);
  for (const [i, [width, height]] of mine.entries()) {
    for (const theme of width === 360 || width === 1280 ? ['dark', 'light'] : [i % 2 ? 'dark' : 'light']) {
      const page = await open(browser, url, { viewport: { width, height }, colorScheme: theme, reducedMotion: 'reduce', bypassCSP: true });
      for (const mode of ['explore', 'native']) {
        for (const screen of SCREENS) {
          const at = `${screen}, ${mode}, ${width} px, ${theme}`;
          await suite.check(`fits: ${at}`, async () => {
            await page.goto(`${url}#/${screen}?mode=${mode}`);
            await settled(page);
            none(await page.evaluate(geometry));
          });
          await suite.check(`structure: ${at}`, () => page.evaluate(() => {
            const levels = [...document.querySelectorAll('h1, h2, h3')].filter((h) => h.checkVisibility() && !h.closest('aside')).map((h) => Number(h.tagName[1]));
            if (levels.filter((l) => l === 1).length !== 1) throw new Error(`${levels.filter((l) => l === 1).length} main headings`);
            if (levels.some((l, i) => i > 0 && l > levels[i - 1] + 1)) throw new Error(`a heading level is skipped: ${levels.join(' ')}`);
          }));
          if (name === 'chromium' || width === 360 || width === 1280) {
            await suite.check(`axe: ${at}`, async () => {
              const r = await axe(page);
              audit.rules_passed = Math.max(audit.rules_passed, r.passes);
              r.incomplete.forEach((x) => audit.needs_review.add(x.replace(/ \(\d+\)/, '')));
              none(r.violations.map((v) => `${v.impact} ${v.id}: ${v.nodes.join(' / ')}`));
            });
          }
          if (shots && name === 'chromium' && (width === 360 || width === 1440)) await page.screenshot({ path: `${shots}/${screen}-${mode}-${width}-${theme}.png`, fullPage: true });
        }
      }
      await suite.check(`no errors: ${width} px, ${theme}`, () => none(page.errors));
      await page.context().close();
    }
  }
  return { ...audit, needs_review: [...audit.needs_review] };
}

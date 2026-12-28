const en = 'en-GB';
export const whole = (n: number): string => Math.round(n).toLocaleString(en);
export const fixed = (n: number, digits: number): string => n.toLocaleString(en, { minimumFractionDigits: digits, maximumFractionDigits: digits });
export function nanoseconds(ns: number): string {
  if (ns < 1000) return `${ns < 100 ? fixed(ns, 1) : whole(ns)} ns`;
  if (ns < 1e6) return `${fixed(ns / 1e3, 1)} µs`;
  return `${fixed(ns / 1e6, 2)} ms`;
}
export function bytes(n: number): string {
  if (n < 1024) return `${whole(n)} B`;
  if (n < 1 << 20) return `${fixed(n / 1024, 1)} KiB`;
  return n < 2 ** 40 ? `${fixed(n / (1 << 20), 1)} MiB` : `${fixed(n / 2 ** 40, 1)} TiB`;
}
export const ratio = (r: { ratio: number; ci95: [number, number] }): string => `${fixed(r.ratio, 2)} (${fixed(r.ci95[0], 2)}–${fixed(r.ci95[1], 2)})`;
export const words = (code: string): string => code.replaceAll('_', ' ').toLowerCase();
export const date = (utc: string): string => new Date(utc).toLocaleDateString(en, { day: 'numeric', month: 'short', year: 'numeric', timeZone: 'UTC' });
export const share = (x: number): string => `${fixed(x * 100, 1)}%`;

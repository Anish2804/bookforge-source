import { type ReactNode, useId, useState } from 'react';
import { bytes } from '../lib/format';
import { Scroll, save, useWidth } from './kit';

interface Axis {
  label: string;
  domain: [number, number];
  log?: boolean;
  format: (n: number) => string;
  ticks?: number[];
}
interface Point {
  x: number;
  y: number;
  readout: string;
}
type Scale = (n: number) => number;

function scale(axis: Axis, from: number, to: number): Scale {
  const f = axis.log ? Math.log10 : (n: number) => n;
  const [a, b] = [f(axis.domain[0]), f(axis.domain[1])];
  return (n) => from + ((f(n) - a) / (b - a || 1)) * (to - from);
}
function ticks(axis: Axis, room: number): number[] {
  if (axis.ticks) return axis.ticks;
  const [lo, hi] = axis.domain;
  const most = Math.max(2, Math.floor(room / 76));
  if (axis.log) {
    const every = [[1, 2, 5], [1, 3], [1]].map((steps) => {
      const out: number[] = [];
      for (let p = Math.floor(Math.log10(lo)); p <= Math.ceil(Math.log10(hi)); ++p) for (const s of steps) if (s * 10 ** p >= lo * 0.999 && s * 10 ** p <= hi * 1.001) out.push(s * 10 ** p);
      return out;
    });
    // Less than a decade: round numbers at even steps read better than one or two powers.
    if (every[0]!.length < 3) return linear(lo, hi, Math.min(most, 6));
    return every.find((t) => t.length <= most) ?? every[2]!.filter((_, i, all) => i % Math.ceil(all.length / most) === 0);
  }
  return linear(lo, hi, most);
}
function linear(lo: number, hi: number, most: number): number[] {
  const raw = (hi - lo) / most;
  const magnitude = 10 ** Math.floor(Math.log10(raw));
  const size = [1, 2, 5, 10].map((m) => m * magnitude).find((s) => s >= raw)!;
  const out: number[] = [];
  for (let t = Math.ceil(lo / size) * size; t <= hi + size * 1e-6; t += size) out.push(Math.abs(t) < size * 1e-6 ? 0 : t);
  return out;
}

/** Memory on a log axis, with ticks at powers of two and halfway between them. */
export function memoryAxis(values: number[]): Axis {
  const domain: [number, number] = [Math.min(...values) * 0.92, Math.max(...values) * 1.08];
  const all = Array.from({ length: 40 }, (_, i) => [2 ** (i + 4), 1.5 * 2 ** (i + 4)]).flat().filter((t) => t >= domain[0] && t <= domain[1]);
  return { label: 'memory of one book, log scale', domain, log: true, format: (n) => bytes(n).replace('.0', ''), ticks: all.length > 6 ? all.filter((t) => Number.isInteger(Math.log2(t))) : all };
}

interface Table {
  head: string[];
  rows: (string | number)[][];
}
const csv = (t: Table): string => [t.head, ...t.rows].map((r) => r.map((c) => (/[",\n]/.test(String(c)) ? `"${String(c).replaceAll('"', '""')}"` : c)).join(',')).join('\n') + '\n';
/** A chart with its conclusion, its keys and the same numbers as a table. */
export function Chart({ title, summary, keys, table, children, note }: { title: string; summary: string; keys?: { name: string; mark: ReactNode }[]; table?: Table; children: ReactNode; note?: ReactNode }) {
  const [open, setOpen] = useState(false);
  const id = useId();
  return (
    <figure className="chart" aria-labelledby={id}>
      <figcaption>
        <h3 id={id}>{title}</h3>
        <p className="small">{summary}</p>
      </figcaption>
      {keys && <ul className="legend">{keys.map((k) => <li key={k.name}><svg viewBox="0 0 20 12" aria-hidden="true">{k.mark}</svg>{k.name}</li>)}</ul>}
      {children}
      {note}
      {table && <div className="actions"><button className="plain" aria-expanded={open} onClick={() => setOpen(!open)}>{open ? 'Hide the table' : 'Show as a table'}</button><button className="plain" onClick={() => save(new Blob([csv(table)], { type: 'text/csv' }), `${title.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '')}.csv`)}>Save as CSV</button></div>}
      {table && open && (
        <Scroll label={`${title}, table`}>
          <table>
            <thead><tr>{table.head.map((h, i) => <th key={h} scope="col" className={i ? 'num' : ''}>{h}</th>)}</tr></thead>
            <tbody>{table.rows.map((r) => <tr key={r.join('|')}>{r.map((c, i) => (i ? <td key={i} className="num">{c}</td> : <th key={i} scope="row">{c}</th>))}</tr>)}</tbody>
          </table>
        </Scroll>
      )}
    </figure>
  );
}

/**
 * Axes, a pointer that finds the nearest point, and arrow keys that walk through the points.
 * The readout has a fixed place under the plot, so it also works by touch and never covers a mark.
 */
export function Plot({ x, y, height = 280, left = 64, points, label, onPick, children }: { x: Axis; y: Axis; height?: number; left?: number; points: Point[]; label: string; onPick?: (index: number) => void; children: (sx: Scale, sy: Scale, active: Point | null, size: { width: number; bottom: number; left: number; right: number }) => ReactNode }) {
  const [attach, width] = useWidth();
  const [active, setActive] = useState<number | null>(null);
  const right = Math.max(left + 40, width - 24); // room for half of the last label
  const bottom = height - 50;
  const sx = scale(x, left, right);
  const sy = scale(y, bottom, 20);
  const shown = active === null ? null : (points[active] ?? null);
  const nearest = (px: number, py: number): number | null => {
    let best: number | null = null;
    let distance = Infinity;
    points.forEach((p, i) => {
      const d = (sx(p.x) - px) ** 2 + (sy(p.y) - py) ** 2;
      if (d < distance) [best, distance] = [i, d];
    });
    return best;
  };
  return (
    <div>
      <div ref={attach} style={{ height }}>
        {width > 0 && (
          <svg width={width} height={height} role="img" aria-label={`${label}. Arrow keys read the points.`} tabIndex={0}
            onPointerMove={(e) => { const r = e.currentTarget.getBoundingClientRect(); setActive(nearest(e.clientX - r.left, e.clientY - r.top)); }}
            onPointerLeave={() => setActive(null)} onBlur={() => setActive(null)}
            onClick={() => active !== null && onPick?.(active)}
            onKeyDown={(e) => {
              const by = { ArrowRight: 1, ArrowUp: 1, ArrowLeft: -1, ArrowDown: -1 }[e.key];
              if (by && points.length) {
                e.preventDefault();
                setActive(((active ?? (by > 0 ? -1 : 0)) + by + points.length) % points.length);
              } else if (e.key === 'Enter' && active !== null) onPick?.(active);
            }}>
            {ticks(y, (bottom - 20) * 1.8).map((t) => (
              <g key={t}><line className="axis" x1={left} x2={right} y1={sy(t)} y2={sy(t)} /><text x={left - 8} y={sy(t) + 4} textAnchor="end">{y.format(t)}</text></g>
            ))}
            {ticks(x, right - left).map((t) => <text key={t} x={sx(t)} y={bottom + 24} textAnchor="middle">{x.format(t)}</text>)}
            <text x={left} y={12}>{y.label}</text>
            <text x={right} y={height - 6} textAnchor="end">{x.label}</text>
            {children(sx, sy, shown, { width, bottom, left, right })}
            {shown && <circle cx={sx(shown.x)} cy={sy(shown.y)} r={7} fill="none" stroke="var(--text)" strokeWidth={2} />}
          </svg>
        )}
      </div>
      <p className="readout" aria-live="polite">{shown ? shown.readout : <span className="muted">Point at the plot, or focus it and use the arrow keys, to read values.</span>}</p>
    </div>
  );
}

interface Interval {
  name: string;
  note?: string;
  ratio: number;
  ci95: [number, number];
  readout: string;
}
/** Ratios against one opponent, with their intervals. Below 1 is better. */
export function Intervals({ rows, axis, label }: { rows: Interval[]; axis: string; label: string }) {
  const [attach, width] = useWidth();
  const names = width < 520 ? 116 : 168;
  const lo = Math.min(0.9, ...rows.map((r) => r.ci95[0])) * 0.94;
  const word = Math.min(0.5, 48 / Math.max(60, width - 12 - names)); // the share of the plot that "slower" needs to the right of 1
  const hi = Math.max(1.1, lo ** (-word / (1 - word)), ...rows.map((r) => r.ci95[1])) * 1.06;
  const marks = [0.25, 0.35, 0.5, 0.7, 1, 1.4, 2, 2.8, 4].filter((t) => t > lo && t < hi);
  const x: Axis = { label: axis, domain: [lo, hi], log: true, format: (n) => String(+n.toFixed(2)), ...(marks.length > 2 && { ticks: marks }) };
  const s = scale(x, names, Math.max(names + 60, width - 12));
  const height = rows.length * 40 + 56;
  return (
    <div ref={attach} style={{ minHeight: height }}>
      {width > 0 && (
        <svg width={width} height={height} role="img" aria-label={label}>
          {ticks(x, width - names).map((t) => <g key={t}><line className="axis" x1={s(t)} x2={s(t)} y1={20} y2={height - 36} /><text x={s(t)} y={height - 22} textAnchor="middle">{x.format(t)}</text></g>)}
          <line className="reference" x1={s(1)} x2={s(1)} y1={16} y2={height - 36} />
          <text x={s(1) - 6} y={12} textAnchor="end">faster</text><text x={s(1) + 6} y={12}>slower</text>
          {rows.map((r, i) => {
            const y = 38 + i * 40;
            const clear = r.ci95[1] < 1 ? 'var(--s1)' : r.ci95[0] > 1 ? 'var(--s4)' : 'var(--muted)';
            return (
              <g key={r.name}>
                <title>{r.readout}</title>
                <text className="strong" x={0} y={y + (r.note ? -4 : 4)}>{r.name}</text>
                {r.note && <text x={0} y={y + 14}>{r.note}</text>}
                <line x1={s(r.ci95[0])} x2={s(r.ci95[1])} y1={y} y2={y} stroke={clear} strokeWidth={2} />
                {r.ci95[1] < 1 ? <circle cx={s(r.ratio)} cy={y} r={5} fill={clear} /> : r.ci95[0] > 1 ? <rect x={s(r.ratio) - 5} y={y - 5} width={10} height={10} fill={clear} /> : <circle cx={s(r.ratio)} cy={y} r={5} fill="var(--panel)" stroke={clear} strokeWidth={2} />}
              </g>
            );
          })}
          <text x={width - 12} y={height - 4} textAnchor="end">{axis}</text>
        </svg>
      )}
    </div>
  );
}
export const INTERVAL_KEYS = [
  { name: 'faster, 95% interval below 1', mark: <circle cx="10" cy="6" r="5" fill="var(--s1)" /> },
  { name: 'inconclusive', mark: <circle cx="10" cy="6" r="4" fill="none" stroke="var(--muted)" strokeWidth="2" /> },
  { name: 'slower, 95% interval above 1', mark: <rect x="5" y="1" width="10" height="10" fill="var(--s4)" /> },
];

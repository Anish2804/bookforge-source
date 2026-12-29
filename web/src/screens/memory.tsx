import { useCallback, useMemo, useState } from 'react';
import { type Layouts, type Summary, useData, useLoaded } from '../lib/data';
import { ask, engineState } from '../lib/engine';
import { bytes, whole, words } from '../lib/format';
import { type MarketEvent, type Session, describe, eventsPage, useSession } from '../lib/session';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { type Draw, Drawing } from '../ui/canvas';
import { Choice, Facts, Figures, Inspector, Notice, Ready, Scroll, Whole } from '../ui/kit';
import { Chart } from '../ui/plot';
import { SessionFilter } from '../ui/session';

interface Touch {
  role: string;
  region: number;
  index: number;
  offset: number;
  bytes: number;
  before?: string;
  after?: string;
}
interface Update {
  outcome: string;
  arena_bytes: number;
  changed_fields: number;
  changed_lines: number;
  regions: { name: string; fields: string; offset: number; element: number; count: number }[];
  lookups: Touch[];
  changes: Touch[];
}
const NONE = '4294967295';
const LINE = 64;
const value = (t: Touch, v: string | undefined): string => (v === NONE && t.bytes === 4 ? 'none' : t.role === 'bits' ? `0x${BigInt(v ?? 0).toString(16)}` : (v ?? ''));

function Map({ update, line, onLine }: { update: Update; line: number | null; onLine: (n: number) => void }) {
  const regions = update.regions;
  const lines = useMemo(() => {
    const all = new globalThis.Map<number, { changed: boolean; region: number }>();
    for (const t of update.lookups) all.set(Math.floor(t.offset / LINE), { changed: false, region: t.region });
    for (const t of update.changes) all.set(Math.floor(t.offset / LINE), { changed: true, region: t.region });
    return [...all].sort((a, b) => a[0] - b[0]);
  }, [update]);
  const place = useCallback((w: number) => {
    const left = w < 520 ? 0 : 168;
    return { left, x: (region: number, offset: number): number => { const r = regions[region]!; return left + ((offset - r.offset) / (r.element * r.count)) * (w - left - 10); } };
  }, [regions]);
  const narrowRow = 36;
  const draw = useCallback<Draw>((g, w, _h, ink) => {
    const { left, x } = place(w);
    regions.forEach((r, i) => {
      const y = i * narrowRow - 4;
      g.fillStyle = ink('text');
      g.textAlign = 'left';
      g.fillText(r.name, 0, left ? y + 23 : y + 9);
      g.fillStyle = ink('raised');
      g.fillRect(left, y + 14, w - left - 4, 18);
    });
    for (const [n, { changed, region }] of lines) {
      const px = x(region, Math.max(n * LINE, regions[region]!.offset));
      const y = region * narrowRow - 4;
      g.fillStyle = ink(changed ? 's2' : 's3');
      g.strokeStyle = ink(changed ? 's2' : 's3');
      g.lineWidth = 2;
      if (changed) g.fillRect(px, y + 11, 6, 24);
      else g.strokeRect(px + 1, y + 12, 5, 22);
      if (n === line) {
        g.strokeStyle = ink('text');
        g.strokeRect(px - 3, y + 8, 12, 30);
      }
    }
  }, [regions, lines, line, place]);
  return (
    <>
      <Drawing draw={draw} height={regions.length * narrowRow + 8} label={`${regions.length} arrays of the book. The update changed ${update.changed_lines} cache lines. The buttons below select one.`}
        onPick={(px, py, w) => {
          const region = Math.floor(py / narrowRow);
          const near = lines.filter(([, l]) => l.region === region).sort((a, b) => Math.abs(place(w).x(region, a[0] * LINE) - px) - Math.abs(place(w).x(region, b[0] * LINE) - px))[0];
          if (near) onLine(near[0]);
        }} />
      <ul className="legend">
        <li><svg viewBox="0 0 20 12" aria-hidden="true"><rect x="7" width="6" height="12" fill="var(--s2)" /></svg>changed line, observed</li>
        <li><svg viewBox="0 0 20 12" aria-hidden="true"><rect x="7" y="1" width="5" height="10" fill="none" stroke="var(--s3)" strokeWidth="2" /></svg>line read by a lookup, inferred</li>
      </ul>
      <div className="actions" role="group" aria-label="Cache lines of this update">
        {lines.slice(0, 24).map(([n, l]) => <button key={n} aria-pressed={n === line} className={n === line ? 'selected' : ''} onClick={() => onLine(n)}>{l.changed ? '■' : '□'} line {whole(n)}</button>)}
        {lines.length > 24 && <span className="small muted">and {whole(lines.length - 24)} more, all in the table</span>}
      </div>
    </>
  );
}

/** The 64 bytes of one cache line with the fields that live there. */
function CacheLine({ update, line }: { update: Update; line: number }) {
  const from = line * LINE;
  const cells: { at: number; bytes: number; name: string; index: number; change: Touch | undefined }[] = [];
  for (const r of update.regions) {
    const end = r.offset + r.element * r.count;
    if (end <= from || r.offset >= from + LINE) continue;
    const fields = [...r.fields.matchAll(/([^:]+):(\d+)\s?/g)].map((m) => [m[1]!, Number(m[2])] as const);
    for (let k = Math.max(0, Math.floor((from - r.offset) / r.element)); k < r.count && r.offset + k * r.element < from + LINE; ++k) {
      let at = r.offset + k * r.element;
      for (const [name, size] of fields) {
        if (at + size > from && at < from + LINE) cells.push({ at, bytes: size, name, index: k, change: update.changes.find((c) => c.offset === at) });
        at += size;
      }
    }
  }
  const said = (c: (typeof cells)[number]): string => (c.change ? `${value(c.change, c.change.before)} → ${value(c.change, c.change.after)}` : 'unchanged');
  // A field that crosses a row of the drawing is drawn in two pieces.
  const pieces = cells.flatMap((c) => {
    const [a, b] = [Math.max(c.at - from, 0), Math.min(c.at + c.bytes - from, LINE)];
    const out: { c: (typeof cells)[number]; start: number; end: number }[] = [];
    for (let x = a; x < b; x = (Math.floor(x / 16) + 1) * 16) out.push({ c, start: x, end: Math.min(b, (Math.floor(x / 16) + 1) * 16) });
    return out;
  });
  return (
    <Chart title={`Line ${whole(line)}: bytes ${whole(from)} to ${whole(from + LINE - 1)} of the book's storage`} summary="The 64 bytes that the processor moves together, sixteen to a row. A box is one field, as wide as its bytes. A framed box was changed by this event."
      table={{ head: ['Offset in line', 'Bytes', 'Element', 'Field', 'Change'], rows: cells.map((c) => [c.at - from, c.bytes, c.index, c.name, said(c)]) }}>
      <Scroll label={`Fields of cache line ${line}`}>
        <div className="bytes">
          {[0, 16, 32, 48].map((r) => <span key={r} className="row" style={{ gridRow: r / 16 + 1 }} aria-hidden="true">+{r}</span>)}
          {pieces.map(({ c, start, end }) => (
            <div key={start} className={`cell ${c.change ? 'changed' : ''}`} style={{ gridRow: Math.floor(start / 16) + 1, gridColumn: `${(start % 16) + 2} / span ${end - start}` }}>
              {end - start > 1 && <span className="muted">{c.name} {whole(c.index)}</span>}{c.change && <b>{said(c)}</b>}
            </div>
          ))}
        </div>
      </Scroll>
    </Chart>
  );
}

const KINDS = ['add', 'execute', 'cancel', 'delete', 'replace'] as const;

function Inspect({ session, layouts }: { session: Session; layouts: Layouts }) {
  const chosen = useStore(settings, (s) => s.layout);
  const at = Math.min(useStore(settings, (s) => s.at), session.events - 1);
  const generation = useStore(engineState, (e) => e.generation);
  const [line, setLine] = useState<number | null>(null);
  const [note, setNote] = useState('');
  const layout = layouts.layouts.find((l) => l.id === chosen);
  const usable = layout && !layout.browser ? layout : layouts.layouts.find((l) => l.id === 'L199')!;
  const result = useLoaded(() => ask<{ event: MarketEvent; update: Update }>(`memory name=${usable.code} trace=${session.path} at=${at}`), `${usable.code}/${session.path}/${at}/${generation}`);
  const move = (to: number): void => { setLine(null); setNote(''); choose({ at: Math.max(0, Math.min(session.events - 1, to)) }); };
  const find = async (kind: string): Promise<void> => {
    for (let from = at + 1; from < session.events; from += 200) {
      const page = await eventsPage(session.path, from, 200);
      const hit = page.items.findIndex((e) => e.kind === kind);
      if (hit >= 0) return move(from + hit);
    }
    setNote(`No later ${kind} in this session.`);
  };
  const options = layouts.layouts.filter((l) => !l.browser).map((l) => [l.id, `${l.id}: ${l.policy.slice(0, 5).join(', ')}`] as const);
  return (
    <>
      <div className="filters">
        <Choice label="Layout" value={usable.id} options={options} onChange={(v) => { setLine(null); choose({ layout: v }); }} />
        <Whole key={`${session.path}/${at}`} label="Events already applied" value={at} min={0} max={session.events - 1} onChange={move} />
        <button onClick={() => move(at - 1)} disabled={at === 0}>−1<span className="hidden"> event</span></button>
        <button className="primary" onClick={() => move(at + 1)} disabled={at >= session.events - 1}>Next event</button>
      </div>
      <div className="actions" role="group" aria-label="Find the next event of one kind">{KINDS.map((k) => <button key={k} onClick={() => void find(k)}>Next {k}</button>)}<span className="small" aria-live="polite">{note}</span></div>
      {layout?.browser && <Notice title={`${layout.id} cannot run here, so ${usable.id} is shown`}>Reason: {layout.browser.reason}.</Notice>}
      <Ready from={result} what="The update" height={640}>
        {({ event, update }) => {
          const first = line ?? (update.changes[0] ? Math.floor(update.changes[0].offset / LINE) : null);
          return (
            <>
              <section aria-labelledby="update">
                <h2 id="update">{describe(event)}</h2>
                <Figures items={[
                  { label: 'Outcome', value: words(update.outcome) }, { label: 'Fields changed', value: whole(update.changed_fields), note: 'observed' },
                  { label: 'Cache lines changed', value: whole(update.changed_lines), note: `of ${whole(update.arena_bytes / LINE)}` }, { label: 'Storage of the book', value: bytes(update.arena_bytes) },
                ]} />
                <Map update={update} line={first} onLine={setLine} />
              </section>
              {first !== null ? <section aria-label="Selected cache line"><CacheLine update={update} line={first} /></section> : <Notice title="No byte changed">The book refused the event or it carries no change. A refused event never alters the storage.</Notice>}
              <section aria-labelledby="touched">
                <h2 id="touched">Every change and lookup</h2>
                <Scroll label="Changes and lookups">
                  <table>
                    <thead><tr><th scope="col">What</th><th scope="col">Array</th><th scope="col" className="num">Element</th><th scope="col" className="num">Offset</th><th scope="col" className="num">Before</th><th scope="col" className="num">After</th></tr></thead>
                    <tbody>
                      {update.lookups.map((t, i) => <tr key={`l${i}`}><th scope="row">{t.role}</th><td>{update.regions[t.region]!.name}</td><td className="num">{whole(t.index)}</td><td className="num">{whole(t.offset)}</td><td colSpan={2} className="muted num">read, inferred</td></tr>)}
                      {update.changes.map((t, i) => <tr key={`c${i}`}><th scope="row">{t.role}</th><td>{update.regions[t.region]!.name}</td><td className="num">{whole(t.index)}</td><td className="num">{whole(t.offset)}</td><td className="num">{value(t, t.before)}</td><td className="num">{value(t, t.after)}</td></tr>)}
                    </tbody>
                  </table>
                </Scroll>
                {update.changed_fields > update.changes.length && <p className="small">The first {whole(update.changes.length)} of {whole(update.changed_fields)} changed fields are listed.</p>}
              </section>
              <Inspector>
                <h3>How to read this</h3>
                <p className="small"><strong>Changes are observed.</strong> The page compares the storage before and after the update, byte by byte.</p>
                <p className="small"><strong>Lookups are inferred</strong> from the algorithm. Searches for a free place or the next best price are not listed.</p>
                <p className="small"><strong>Cache hits and misses are unknown.</strong> No machine reports them for a single event. Totals over whole native runs are in the evidence lab.</p>
                <Facts rows={[['Event', `${whole(at + 1)} of ${whole(session.events)}`], ['Sequence', whole(event.seq)], ['Not stored here', 'the two best prices and the free-list heads; they live in the book object']]} />
                <div className="actions"><button onClick={() => choose({ screen: 'book', at: at + 1 })}>See the book after this event</button></div>
              </Inspector>
            </>
          );
        }}
      </Ready>
    </>
  );
}

function Loaded({ data }: { data: Summary }) {
  const session = useSession(data);
  const layouts = useData('layouts');
  return (
    <>
      <SessionFilter data={data} />
      <Ready from={session} what="The session" height={700}>{(s) => <Ready from={layouts} what="The layout registry" height={700}>{(l) => <Inspect session={s} layouts={l} />}</Ready>}</Ready>
    </>
  );
}

export default function MemoryInspector() {
  const summary = useData('summary');
  const mode = useStore(settings, (s) => s.mode);
  return (
    <>
      <header><h1>Memory inspector</h1><p>Apply one event and see which bytes of the book it changes.</p></header>
      {mode === 'native' && <Notice title="No native cache measurements per event" actions={<button onClick={() => choose({ mode: 'explore' })}>Explore in the browser</button>}>Hardware counters were read for whole runs of six workloads, not for single events, so they cannot be drawn here. The totals are in the evidence lab.</Notice>}
      <Ready from={summary} what="The session settings" height={800}>{(data) => <Loaded data={data} />}</Ready>
    </>
  );
}

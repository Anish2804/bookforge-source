import { useState } from 'react';
import { type Layouts, type Rejection, type Summary, useData, useLoaded } from '../lib/data';
import { ask, engineState, failureOf, generateTrace, text } from '../lib/engine';
import { bytes, fixed, nanoseconds, whole, words } from '../lib/format';
import { EVENTS, type SessionSpec, sessionSpec, useSession } from '../lib/session';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Facts, Failed, Inspector, Notice, Provenance, Ready, Scroll, Segments } from '../ui/kit';
import { Chart } from '../ui/plot';
import { SessionFilter } from '../ui/session';

const AXES: Record<string, { name: string; values: Record<string, [string, string]> }> = {
  ids: { name: 'Order id index', values: { direct: ['Direct', 'one entry per legal id; one read, large for sparse ids'], open: ['Hash table', 'open addressing; size follows the orders, not the ids'], paged: ['Paged', 'a directory of small pages; only used pages take space'] } },
  prices: { name: 'Price levels', values: { dense: ['Dense', 'one level per legal price'], sorted: ['Sorted', 'a sorted array of live levels; inserts shift neighbours'], bitmap: ['Dense and bitmap', 'one level per price, plus one bit each'], centred: ['Centred window', 'a window around the touch, distant prices sorted apart'] } },
  best: { name: 'Finding the next best', values: { scan: ['Scan', 'walk from the old best price'], tree: ['Bitmap tree', 'a few words lead to the next level'] } },
  queue: { name: 'Orders in a level', values: { totals: ['Totals only', 'no queue position; a separate, simpler contract'], linked: ['Linked', 'each order points to its neighbours'], chunked: ['Chunked', 'orders in blocks, fewer jumps, more memory'] } },
  records: { name: 'Order record', values: { joined: ['Joined', 'all fields in one 64-byte line'], split: ['Hot and cold', '16 hot bytes apart from 32 cold ones'] } },
  pages: { name: 'Memory pages', values: { ordinary: ['4 KiB', 'the default'], huge: ['2 MiB', 'fewer address translations'] } },
  prefetch: { name: 'Prefetch', values: { none: ['None', 'reads when needed'], next: ['Next event', 'hints for the following event'], window: ['Window', 'hints for several events ahead'] } },
};
const PARTS = ['Id index', 'Price levels', 'Queues', 'Order records'];
const RECORDS: Record<string, { name: string; bytes: number; hot: boolean }[]> = {
  split: [{ name: 'price and side', bytes: 4, hot: true }, { name: 'quantity', bytes: 4, hot: true }, { name: 'next', bytes: 4, hot: true }, { name: 'previous', bytes: 4, hot: true }, { name: 'order id', bytes: 8, hot: false }, { name: 'added sequence', bytes: 8, hot: false }, { name: 'added time', bytes: 8, hot: false }, { name: 'original quantity', bytes: 4, hot: false }, { name: 'generation', bytes: 4, hot: false }],
  joined: [{ name: 'price and side', bytes: 4, hot: true }, { name: 'quantity', bytes: 4, hot: true }, { name: 'next', bytes: 4, hot: true }, { name: 'previous', bytes: 4, hot: true }, { name: 'order id', bytes: 8, hot: true }, { name: 'added sequence', bytes: 8, hot: true }, { name: 'added time', bytes: 8, hot: true }, { name: 'original quantity', bytes: 4, hot: true }, { name: 'generation', bytes: 4, hot: true }, { name: 'unused', bytes: 16, hot: true }],
};

/** The same rules as the registry: two books must fit, because recovery builds a second one beside the first. */
function eligibility(parts: number[] | null, huge: boolean, budget: number): { total: number | null; refusal: Rejection | null } {
  if (!parts) return { total: null, refusal: { code: 'UNBOUNDED_ID_WINDOW', reason: 'the declared id range cannot be mapped directly' } };
  const page = huge ? 2 ** 21 : 4096;
  const total = Math.ceil(parts.reduce((a, b) => a + b, 0) / page) * page;
  return { total, refusal: 2 * total > budget ? { code: 'MEMORY_BUDGET', reason: `two books need ${bytes(2 * total)}, the budget is ${bytes(budget)}` } : null };
}

function RecordFields({ kind }: { kind: string }) {
  const fields = RECORDS[kind]!;
  const lines = kind === 'split' ? [fields.filter((f) => f.hot), fields.filter((f) => !f.hot)] : [fields];
  return (
    <Chart title="One order in memory" summary={kind === 'split' ? 'An update touches 16 hot bytes; four orders share a cache line. The cold part is read only by queries and audits.' : 'Every field shares one 64-byte line, so nothing is ever far away and nothing is ever left out.'}
      table={{ head: ['Field', 'Bytes', 'Read by updates'], rows: fields.map((f) => [f.name, f.bytes, f.hot ? 'same line' : 'no']) }}>
      {lines.map((line, i) => (
        <div key={i}>
        <svg viewBox="0 0 64 12" preserveAspectRatio="none" height={28} role="img" aria-label={line.map((f) => `${f.name} ${f.bytes} bytes`).join(', ')}>
          {line.map((f, j) => {
            const x = line.slice(0, j).reduce((n, g) => n + g.bytes, 0);
            return (
                <rect key={f.name} x={x + 0.1} y={1} width={f.bytes - 0.2} height={10} vectorEffect="non-scaling-stroke" fill={f.name === 'unused' ? 'none' : `var(--${i === 0 ? 's1' : 's3'})`} stroke={f.name === 'unused' ? 'var(--muted)' : 'none'} strokeDasharray="3 3" />
            );
          })}
        </svg>
        <p className="fine muted">{line.map((f) => `${f.name} ${f.bytes}`).join(', ')}. The full width is 64 bytes.</p>
        </div>
      ))}
    </Chart>
  );
}

function BrowserCheck({ kernel, path, disabled }: { kernel: string; path: string; disabled: Rejection | null }) {
  const [state, setState] = useState<{ kernel: string; text: string } | { kernel: string; failure: ReturnType<typeof failureOf> } | null>(null);
  const [busy, setBusy] = useState(false);
  const run = async (): Promise<void> => {
    setBusy(true);
    try {
      const [mine, reference] = await Promise.all([ask<{ outcomes_crc32: number; final_state_crc32: number; measured: number; pass_ns: number[] }>(`kernel name=${kernel} trace=${path} reps=5`), ask<{ outcomes_crc32: number; final_state_crc32: number }>(`kernel name=B2 trace=${path}`)]);
      const same = mine.outcomes_crc32 === reference.outcomes_crc32 && mine.final_state_crc32 === reference.final_state_crc32;
      const median = [...mine.pass_ns].sort((a, b) => a - b)[2]! / mine.measured;
      setState({ kernel, text: `${same ? 'Correct: every outcome and the final book match the reference and the hand-written book.' : 'Different from the reference. This would be a defect.'} Median pass in this browser: ${fixed(median, 0)} ns per event. A browser timing says nothing about native speed.` });
    } catch (e) {
      setState({ kernel, failure: failureOf(e) });
    }
    setBusy(false);
  };
  if (disabled) return <Notice title="This browser cannot run this layout">Reason: {disabled.reason}. Its native measurements are under “Measured native runs”.</Notice>;
  return (
    <>
      <div className="actions"><button className="primary" disabled={busy} onClick={() => void run()}>{busy ? 'Checking…' : 'Run and check it here'}</button></div>
      <div aria-live="polite">{state?.kernel === kernel && ('text' in state ? <p className="small">{state.text}</p> : <Failed failure={state.failure} what="The layout did not run" />)}</div>
    </>
  );
}

function useFootprints(spec: SessionSpec) {
  const generation = useStore(engineState, (e) => e.generation);
  const v = spec.values;
  const seed = useStore(settings, (s) => s.seed);
  return useLoaded(async () => {
    const trace = await generateTrace(spec.args, seed, EVENTS);
    const p = JSON.parse(await text(`profile trace=${trace.path}`)) as { max_orders: number; price_span: number; id_span: number };
    return ask<Record<string, number[] | null>>(`footprints max_orders=${p.max_orders} price_lo=${v.price_lo} price_hi=${v.price_hi} id_hi=${p.id_span}`);
  }, `${spec.name}/${seed}/${generation}`);
}

function Studio({ data, layouts }: { data: Summary; layouts: Layouts }) {
  const chosen = useStore(settings, (s) => s.layout);
  const mode = useStore(settings, (s) => s.mode);
  const name = useStore(settings, (s) => s.session);
  const spec = sessionSpec(data, name);
  const session = useSession(data);
  const footprints = useFootprints(spec);
  const axes = Object.entries(layouts.axes);
  const layout = layouts.layouts.find((l) => l.id === chosen) ?? layouts.layouts[198]!;
  const pick = (axis: number, value: string): void => {
    const policy = layout.policy.map((v, i) => (i === axis ? value : v));
    choose({ layout: layouts.layouts.find((l) => l.policy.join() === policy.join())!.id });
  };
  const aliases = layouts.layouts.filter((l) => l.code === layout.code && !l.rejection);
  const parts = footprints.data && layout.code in footprints.data ? footprints.data[layout.code]! : null;
  const known = footprints.data !== null && layout.code in footprints.data;
  const e = eligibility(parts, layout.policy[5] === 'huge', spec.budget);
  return (
    <>
      <SessionFilter data={data} />
      <section aria-labelledby="axes">
        <h2 id="axes">Layout {layout.id}</h2>
        <div className="split">
          {axes.map(([axis, values], i) => (
            <div key={axis}>
              <h3>{AXES[axis]!.name}</h3>
              <Segments label={AXES[axis]!.name} value={layout.policy[i]!} options={values.map((v) => ({ value: v, label: AXES[axis]!.values[v]![0] }))} onChange={(v) => pick(i, v)} />
              <p className="small muted">{AXES[axis]!.values[layout.policy[i]!]![1]}</p>
            </div>
          ))}
        </div>
        <div aria-live="polite">
          {layout.rejection ? <Notice tone="warn" title="This combination cannot work">Reason: {layout.rejection.reason}. Choose “Scan”, or another price structure.</Notice>
            : known && e.refusal ? <Notice tone="warn" title="Not eligible for this session">Reason: {e.refusal.reason}. Choose a more compact id index or price structure.</Notice>
              : known && <Notice title="Eligible for this session">Two books need {bytes(2 * e.total!)} of {bytes(spec.budget)}.</Notice>}
        </div>
      </section>
      {!layout.rejection && (
        <div className="split">
          <div>
            <Ready from={footprints} what="The memory estimate" height={280}>
              {() => (parts ? (
                <Chart title="Memory of one book" summary={`${bytes(parts.reduce((a, b) => a + b, 0))} before rounding to pages. ${PARTS[parts.indexOf(Math.max(...parts))]} takes the most.`}>
                  <ul className="rows">{parts.map((b, i) => <li className="track" key={PARTS[i]}><span className="small">{PARTS[i]} <strong>{b === 0 ? 'none' : bytes(b)}</strong></span><div className="meter" aria-hidden="true"><div style={{ width: `${(b / Math.max(...parts)) * 100}%` }} /></div></li>)}</ul>
                </Chart>
              ) : known ? <Notice tone="warn" title="No memory estimate">Reason: {e.refusal!.reason}.</Notice>
                : <Notice title="No live memory estimate for this layout">Reason: {layout.browser?.reason ?? 'the browser module does not contain it'}. Switch the native-only choices back to see one.</Notice>)}
            </Ready>
          </div>
          <div><RecordFields kind={layout.policy[4]!} /></div>
        </div>
      )}
      {mode === 'native' ? <Measured id={layout.id} /> : (
        <section aria-labelledby="check">
          <h2 id="check">Check it in this browser</h2>
          <p>Replays the chosen session through this layout and compares every outcome with the readable reference.</p>
          {layout.rejection ? <Notice title="Nothing to run">Reason: {layout.rejection.reason}.</Notice> : <Ready from={session} what="The session" height={80}>{(s) => <BrowserCheck kernel={layout.code} path={s.path} disabled={layout.browser} />}</Ready>}
        </section>
      )}
      <Inspector>
        <h3>{layout.id}</h3>
        <Facts rows={[['Contract', layout.policy[3] === 'totals' ? 'price totals only' : 'full order queue'], ['Program', <code key="c">{layout.rejection ? 'none' : layout.code.replace('cand_', '').replaceAll('_', ' ')}</code>], ['Same program', layout.rejection ? 'none' : `${aliases.length} registered layouts`], ['In this browser', layout.browser ? 'no' : 'yes']]} />
        {!layout.rejection && aliases.length > 1 && (
          <>
            <p className="small">Layouts share one program when they differ only in page size or prefetch, or when two descriptions mean the same structure.</p>
            <div className="actions">{aliases.map((l) => <button key={l.id} aria-pressed={l.id === layout.id} className={l.id === layout.id ? 'selected' : ''} title={l.policy.join(', ')} onClick={() => choose({ layout: l.id })}>{l.id}</button>)}</div>
          </>
        )}
      </Inspector>
    </>
  );
}

function Measured({ id }: { id: string }) {
  const race = useData('race');
  return (
    <section aria-labelledby="measured">
      <h2 id="measured">Measured on the test machine</h2>
      <Ready from={race} what="The race results" height={320}>
        {(r) => (
          <>
            <Scroll label={`Measurements of layout ${id}`}>
              <table>
                <caption>{id} in the screening round of each validation workload</caption>
                <thead><tr><th scope="col">Workload</th><th scope="col" className="num">Time per update</th><th scope="col" className="num">Rank</th><th scope="col" className="num">p99</th><th scope="col" className="num">Memory</th></tr></thead>
                <tbody>
                  {Object.entries(r.regimes).map(([k, g]) => {
                    const m = g.screen.level3[id];
                    const all = Object.values(g.screen.level3).map((x) => x[0]).sort((a, b) => a - b);
                    return <tr key={k}><th scope="row">{words(k)}</th>{m ? <><td className="num">{nanoseconds(m[0])}</td><td className="num">{whole(all.indexOf(m[0]) + 1)} of {all.length}</td><td className="num">{nanoseconds(m[1])}</td><td className="num">{bytes(m[2])}</td></> : <td colSpan={4} className="muted">not measured: over the memory budget, or without a queue</td>}</tr>;
                  })}
                </tbody>
              </table>
            </Scroll>
            <Provenance source={r.source}>Two passes over 100,000 events each. Screening ranks layouts; it is too short to compare two close ones.</Provenance>
          </>
        )}
      </Ready>
    </section>
  );
}

export default function LayoutStudio() {
  const summary = useData('summary');
  const layouts = useData('layouts');
  return (
    <>
      <header><h1>Layout studio</h1><p>Seven choices make 864 combinations. 756 can be correct; the session's limits decide which of them are eligible.</p></header>
      <Ready from={summary} what="The session settings" height={900}>{(data) => <Ready from={layouts} what="The layout registry" height={900}>{(l) => <Studio data={data} layouts={l} />}</Ready>}</Ready>
    </>
  );
}

import { useEffect, useState } from 'react';
import { type Summary, useData } from '../lib/data';
import { engineState } from '../lib/engine';
import { bytes, fixed, nanoseconds, ratio, whole, words } from '../lib/format';
import { recording, viewAges } from '../lib/recording';
import { settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { drawDelays } from '../ui/canvas';
import { Contents, Facts, Figures, Inspector, Notice, Provenance, Ready, Scroll, Segments, Verdict, verdict } from '../ui/kit';
import { Pipeline } from '../ui/pipeline';
import { Connection, Watch } from '../ui/live';
import { Chart, Plot } from '../ui/plot';
import { PARTITIONS, causeText } from '../ui/stage';

const longTasks: number[] = [];
if (typeof PerformanceObserver !== 'undefined' && PerformanceObserver.supportedEntryTypes.includes('longtask')) {
  new PerformanceObserver((l) => longTasks.push(...l.getEntries().map((e) => e.duration))).observe({ type: 'longtask', buffered: true });
}

/** What this page itself costs, apart from the engine it shows. */
function PageHealth() {
  const [, tick] = useState(0);
  const engine = useStore(engineState, (e) => e);
  useEffect(() => {
    const timer = setInterval(() => tick((n) => n + 1), 1000);
    return () => clearInterval(timer);
  }, []);
  const p95 = (v: number[]): string => (v.length < 20 ? 'fewer than 20 samples' : `${fixed([...v].sort((a, b) => a - b)[Math.floor(v.length * 0.95)]!, 1)} ms`);
  const heap = (performance as { memory?: { usedJSHeapSize: number } }).memory?.usedJSHeapSize;
  return (
    <section aria-labelledby="page-health">
      <h2 id="page-health">This page</h2>
      <Facts rows={[
        ['Engine', engine.phase === 'ready' ? `running, started in ${fixed(engine.about!.load_ms, 0)} ms, ${whole(engine.about!.kernels.length)} books built in` : engine.phase === 'failed' ? `stopped: ${engine.failure!.message}` : engine.phase === 'loading' ? 'starting' : 'not needed yet; it starts with the first session'],
        ['Position to view, p95', p95(viewAges)], ['View to screen, p95', p95(drawDelays)],
        ['Pauses over 50 ms', PerformanceObserver.supportedEntryTypes.includes('longtask') ? whole(longTasks.length) : 'unavailable: this browser does not report them'],
        ['Script memory', heap === undefined ? 'unavailable: this browser does not report it' : bytes(heap)],
      ]} />
    </section>
  );
}

function Engine({ data }: { data: Summary }) {
  const e = data.engine;
  const curve = e.load_curve.filter((l) => l.stable);
  const points = curve.flatMap((l) => (['p50', 'p99', 'p99.9'] as const).map((q) => ({ x: l.load_percent, y: l.ns[q], q, readout: `${l.load_percent}% load, ${fixed(l.rate / 1e6, 1)} million messages per second: ${q} ${nanoseconds(l.ns[q])}` })));
  const colour = { p50: 's1', p99: 's3', 'p99.9': 's2' } as const;
  return (
    <section aria-labelledby="engine">
      <h2 id="engine">The integrated engine</h2>
      <Figures items={[
        { label: 'Capacity, one core', value: `${fixed(e.capacity.messages_per_s / 1e6, 1)} million/s`, note: 'decoded, applied and published' },
        { label: 'Against the hand-written book', value: ratio(e.capacity.engine_vs_hand_time['1']!), note: 'time, same surroundings' },
        { label: 'UDP on one machine', value: `${whole(e.udp.sustainable_per_s)}/s`, note: `sustained without loss; at ${whole(e.udp.rate)}/s, p99 ${nanoseconds(e.udp.ns.p99)}` },
        { label: 'Memory per live order', value: `${fixed(e.memory.engine!.bytes_per_live_order, 0)} B`, note: verdict(e.memory.engine!.verdict) },
        { label: 'Idle processor use', value: `${fixed(Math.max(...e.idle.cpu_percent), 2)}%`, note: verdict(e.idle.verdict) },
        { label: 'Longest wait for the journal', value: nanoseconds(data.io.journal.append_max_ns.ring), note: `${nanoseconds(data.io.journal.append_max_ns.direct)} without a thread for the disk` },
      ]} />
      <Chart title="Latency rises long before capacity is reached" summary={`From a message's planned arrival to its published view. The tail grows from ${nanoseconds(curve[0]!.ns['p99.9'])} at ${curve[0]!.load_percent}% load to ${nanoseconds(curve.at(-1)!.ns['p99.9'])} at ${curve.at(-1)!.load_percent}%, mostly from moments when the system takes the core away.`}
        keys={(['p50', 'p99', 'p99.9'] as const).map((q) => ({ name: q, mark: <><path d="M0 6h20" stroke={`var(--${colour[q]})`} strokeWidth="2" strokeDasharray={q === 'p50' ? undefined : q === 'p99' ? '8 4' : '2 3'} /><circle cx="10" cy="6" r="4" fill={`var(--${colour[q]})`} /></> }))}
        table={{ head: ['Load', 'p50', 'p99', 'p99.9', 'max'], rows: e.load_curve.map((l) => [`${l.load_percent}%${l.stable ? '' : ', overloaded'}`, nanoseconds(l.ns.p50), nanoseconds(l.ns.p99), nanoseconds(l.ns['p99.9']), nanoseconds(l.ns.max)]) }}>
        <Plot label="Latency by load" points={points} x={{ label: 'load, percent of capacity', domain: [0, 100], format: (n) => `${n}%` }} y={{ label: 'latency, log scale', domain: [Math.min(...points.map((p) => p.y)) * 0.7, Math.max(...points.map((p) => p.y)) * 1.4], log: true, format: (n) => nanoseconds(n).replace('.0', '') }}>
          {(sx, sy) => (['p50', 'p99', 'p99.9'] as const).map((q) => (
            <g key={q}>
              <path d={curve.map((l, i) => `${i ? 'L' : 'M'}${sx(l.load_percent)} ${sy(l.ns[q])}`).join('')} fill="none" stroke={`var(--${colour[q]})`} strokeWidth={2} strokeDasharray={q === 'p50' ? undefined : q === 'p99' ? '8 4' : '2 3'} />
              {curve.map((l) => <circle key={l.load_percent} cx={sx(l.load_percent)} cy={sy(l.ns[q])} r={4} fill={`var(--${colour[q]})`} stroke="var(--canvas)" strokeWidth={2} />)}
            </g>
          ))}
        </Plot>
      </Chart>
      <Scroll label="Queue wait">
        <table>
          <caption>Waiting in the queue between two threads, at half load. The target for the published view was {words(e.view.target)}.</caption>
          <thead><tr>{(['p50', 'p95', 'p99', 'p99.9', 'p99.99', 'max'] as const).map((q) => <th key={q} scope="col" className="num">{q}</th>)}</tr></thead>
          <tbody><tr>{(['p50', 'p95', 'p99', 'p99.9', 'p99.99', 'max'] as const).map((q) => <td key={q} className="num">{nanoseconds(e.view.queue_wait_ns[q])}</td>)}</tr></tbody>
        </table>
      </Scroll>
      <Provenance source={e.source}>{data.machine.cpu_model}. Synthetic messages, decoded from the wire format in memory.</Provenance>
    </section>
  );
}

function Incidents() {
  const transitions = useStore(recording, (r) => r.transitions).filter((t) => t.from === 'READY' && t.to !== 'STOPPED');
  return (
    <section aria-labelledby="incidents">
      <h2 id="incidents">Incidents of the open recording</h2>
      {transitions.length === 0 ? <p className="small muted">None. Record a disturbed session under <a href="#/recovery">Recovery</a>.</p> : <ul className="rows">{transitions.map((t) => <li key={`${t.partition}/${t.position}`} className="small">Partition {PARTITIONS[t.partition]} stopped being ready at input {whole(t.position)}: {causeText(t.cause)}, message {whole(t.next)}.</li>)}</ul>}
    </section>
  );
}

const METHODS = [
  ['Correctness first', 'Every layout is compared with a readable reference after each event, and the reference with a separate Python program. A layout that differs is not measured.'],
  ['One update at a time', 'Each update is timed alone with the processor\'s own cycle counter. Percentiles come from single updates, never from averages of batches.'],
  ['Paired runs', 'Books take turns in random order inside a block. Ratios are formed inside each block, with a 95% t interval over the logarithms.'],
  ['Rules before results', 'Protocols are committed before their campaign. The final test was run once, on a selection frozen before.'],
  ['Independent judge', 'A separate program reads only packets and published messages, and decides whether each allowed decision was safe.'],
] as const;
const LIMITS = [
  'All data is synthetic. Real sessions may favour other layouts.', 'One laptop processor was tested. Its clock speed changes, and other programs share its cores.', 'Hardware counters were read for the books on six workloads, not for the whole engine. They show what happened, not why.',
  'No real network was involved. Packets crossed the loopback interface or were simulated.', 'A snapshot format was invented for this project; exchanges use their own.', 'A strategy that may act is not advised to act. This is not a trading system.',
] as const;
const GLOSSARY = [
  ['Book', 'all orders waiting at an exchange for one instrument'], ['Level', 'the orders at one price, oldest first'], ['Best price', 'the highest bid or the lowest ask'], ['Line', 'one of two identical copies of a feed; packets can be lost on either'], ['Partition', 'a group of instruments that share one numbered feed'],
  ['Gap', 'a message number that is known to exist and has not arrived'], ['Snapshot', 'the complete book at one message number'], ['p99', 'the time that 99 of 100 updates stay below'], ['95% interval', 'if the whole experiment were repeated, 95 of 100 such intervals would hold the true ratio'], ['Held-out', 'kept away from every choice until the final test'], ['Tick', 'the smallest price step'],
] as const;

function Requirements({ all }: { all: Summary['requirements'] }) {
  const open = all.filter((r) => r.status !== 'VERIFIED');
  const [which, setWhich] = useState<'open' | 'all'>(open.length ? 'open' : 'all');
  return (
    <>
      <p>{all.length - open.length} of {all.length} requirements have evidence for everything they ask. The others say what is missing.</p>
      <Segments label="Requirements shown" value={which} options={[{ value: 'open', label: `Open ${open.length}`, disabled: open.length === 0 }, { value: 'all', label: `All ${all.length}` }]} onChange={setWhich} />
      <Scroll label="Requirements">
        <table>
          <thead><tr><th scope="col">Requirement</th><th scope="col">Status</th><th scope="col">Limit</th></tr></thead>
          <tbody>{(which === 'open' ? open : all).map((r) => <tr key={r.id}><th scope="row">{r.requirement}<br /><span className="fine muted">{r.id}{r.evidence && <>, <code>{r.evidence}</code></>}</span></th><td><Verdict of={r.status} /></td><td>{r.limitation || 'none recorded'}</td></tr>)}</tbody>
        </table>
      </Scroll>
    </>
  );
}

const REPEAT = [
  ['tools/bf verify P11', 'every engine measurement on this page'], ['tools/bf bench tail', 'the slowest messages, over long runs'], ['tools/bf bench io', 'journal and receiving'], ['tools/bf forge evaluate --split holdout --confirm', 'repeats the final test and compares it with the record'], ['tools/bf test differential --seeds 1000', 'layouts against both references'],
] as const;

export default function System() {
  const summary = useData('summary');
  const mode = useStore(settings, (s) => s.mode);
  return (
    <>
      <header><h1>System and methods</h1><p>How the engine behaves as a whole, how the numbers were made, and what they do not show.</p></header>
      <Ready from={summary} what="The system measurements" height={1400}>
        {(data) => {
          const page = <PageHealth key="page" />;
          const engine = <Engine key="engine" data={data} />;
          return (
            <>
              <Contents items={[['architecture', 'Architecture'], ['engine', 'Measurements'], ['release', 'What is open'], ['methods', 'Methods'], ['repeat', 'Repeat it'], ['limits', 'Limits'], ['glossary', 'Glossary'], ['live', 'Live engine'], ['page-health', 'This page']]} />
              <section aria-labelledby="architecture"><h2 id="architecture">Architecture</h2><Pipeline data={data} /></section>
              {mode === 'live' ? [page, engine] : mode === 'native' ? [engine, page] : [page, engine]}
              <section aria-labelledby="live"><h2 id="live">Live local engine</h2><Connection /><Watch /></section>
              <Incidents />
              <section aria-labelledby="release">
                <h2 id="release">What is proven, and what is open</h2>
                <Requirements all={data.requirements} />
              </section>
              <section aria-labelledby="methods"><h2 id="methods">Methods</h2><ul className="rows">{METHODS.map(([k, v]) => <li key={k}><strong>{k}.</strong> {v}</li>)}</ul></section>
              <section aria-labelledby="repeat"><h2 id="repeat">Repeat it</h2><p>From the source, on a machine with nothing else running and on mains power.</p><Facts rows={REPEAT.map(([c, what]) => [what, <code key={c}>{c}</code>])} /></section>
              <section aria-labelledby="limits"><h2 id="limits">Limits</h2><ul className="rows">{LIMITS.map((l) => <li key={l}>{l}</li>)}</ul></section>
              <section aria-labelledby="glossary"><h2 id="glossary">Glossary</h2><Facts rows={GLOSSARY} /></section>
              <Inspector>
                <h3>Test machine</h3>
                <Facts rows={[['Processor', data.machine.cpu_model], ['Kernel', data.machine.kernel], ['Governor', data.machine.governor], ['Mains power', data.machine.on_ac_power === '1' ? 'yes' : 'no'], ['Counters', 'closed to ordinary programs; read once for the books, by the owner'], ['Timer cost', nanoseconds(data.calibration.empty_bracket_ns)]]} />
                {data.requirements.some((r) => r.status === 'BLOCKED') && <Notice title="One requirement is blocked">Counter evidence needs a system setting that this project leaves alone.</Notice>}
              </Inspector>
            </>
          );
        }}
      </Ready>
    </>
  );
}

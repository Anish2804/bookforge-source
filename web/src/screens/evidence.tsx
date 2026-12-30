import { useState } from 'react';
import { type Objective, type Runs, type SubjectStats, type Summary, useData } from '../lib/data';
import { bytes, date, fixed, nanoseconds, ratio, share, whole, words } from '../lib/format';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Choice, Contents, Facts, Inspector, Notice, Provenance, Ready, Scroll, Segments, Verdict } from '../ui/kit';
import { Chart, INTERVAL_KEYS, Intervals, Plot, memoryAxis } from '../ui/plot';

const SUBJECTS: Record<string, { name: string; colour: string; dash?: string }> = {
  B0: { name: 'B0, standard containers', colour: 's2', dash: '2 3' }, B1: { name: 'B1, hash and sorted arrays', colour: 's3', dash: '8 4' }, B2: { name: 'B2, hand-written ladder', colour: 's1' },
};
const QUANTILES = ['p50', 'p95', 'p99', 'p99.9', 'p99.99', 'max'] as const;

function Holdout({ data }: { data: Summary }) {
  const [objective, setObjective] = useState<Objective>('throughput');
  const rows = Object.entries(data.holdout.regimes).map(([k, r]) => {
    const o = r.objectives[objective];
    return { name: words(k), note: r.seen ? `against ${o.strongest_eligible_baseline.replace(/[/:]/g, ' ')}` : 'new kind of workload', ...o.ratio, o, key: k, seen: r.seen, readout: `${words(k)}: ${ratio(o.ratio)} of the time of ${o.strongest_eligible_baseline}, layout ${o.selected}` };
  });
  const faster = rows.filter((r) => r.ci95[1] < 1).length;
  const slower = rows.filter((r) => r.ci95[0] > 1);
  return (
    <section aria-labelledby="holdout">
      <h2 id="holdout">The frozen selection on sessions it never saw</h2>
      <Segments label="Goal" value={objective} options={[{ value: 'throughput', label: 'Time per update' }, { value: 'p99', label: 'p99' }]} onChange={setObjective} />
      <Chart title={`Faster in ${faster}, slower in ${slower.length}, open in ${rows.length - faster - slower.length} of ${rows.length} workloads`}
        summary="Each selected layout against the strongest baseline that fits the same memory, chosen afterwards. The four new kinds of workload use a fallback rule."
        keys={INTERVAL_KEYS} table={{ head: ['Workload', 'Known kind', 'Layout', 'Opponent', 'Ratio (95% interval)', 'Pairs', 'Loss against best of eight'], rows: rows.map((r) => [r.name, r.seen ? 'yes' : 'no', r.o.selected, r.o.strongest_eligible_baseline, ratio(r), r.n, r.o.regret_percent == null ? 'unavailable' : `${fixed(r.o.regret_percent, 1)}%`]) }}>
        <Intervals label="Selected layouts against the strongest baseline" axis="time relative to the baseline, log scale" rows={rows} />
      </Chart>
      {slower.length > 0 && <Notice tone="warn" title={`Regression: ${slower.map((r) => r.name).join(', ')}`}>The interval lies above 1, so the selected layout is slower there. The result stays as recorded; this test data is spent and cannot be used to tune a better rule.</Notice>}
      <Provenance source={data.holdout.source}>Selection {data.holdout.selection}. Ten paired trials per workload, 500,000 updates each, one pinned core. {data.machine.cpu_model}. Decoded updates only.</Provenance>
    </section>
  );
}

function Latency({ data, runs }: { data: Summary; runs: Runs }) {
  const [shape, setShape] = useState<'histogram' | 'cdf'>('histogram');
  const names = Object.keys(data.baseline.stats);
  const [left, setLeft] = useState('B1');
  const [right, setRight] = useState('B2');
  const tick = data.calibration.ns_per_tick;
  const shown = [...new Set([left, right])];
  const series = shown.map((name) => {
    const bins = runs.histogram[name]!;
    const total = bins.reduce((n, [, c]) => n + c, 0);
    if (shape === 'cdf') {
      let below = 0;
      return { name, total, points: bins.map(([t, c]) => { below += c; return { x: t * tick, y: Math.max((total - below) / total, 0.4 / total) }; }) };
    }
    // Equal steps on the log axis; the recorded bins are finer than the plot.
    const STEP = 1.06;
    const merged = new Map<number, number>();
    for (const [t, c] of bins) { const b = Math.floor(Math.log(t * tick) / Math.log(STEP)); merged.set(b, (merged.get(b) ?? 0) + c); }
    const first = Math.min(...merged.keys());
    const last = Math.max(...merged.keys());
    return { name, total, points: Array.from({ length: last - first + 1 }, (_, i) => ({ x: STEP ** (first + i + 0.5), y: (merged.get(first + i) ?? 0) / total })) };
  });
  const all = series.flatMap((s) => s.points);
  const least = 1e-7;
  const highest = shape === 'cdf' ? 1 : Math.max(...all.map((p) => p.y)) * 1.1;
  const points = series.flatMap((s) => s.points.filter((p) => p.y > 0).filter((_, i, list) => i % Math.ceil(list.length / 160) === 0).map((p) => ({ x: p.x, y: Math.max(p.y, least), readout: shape === 'cdf' ? `${s.name}: ${p.y < 1e-4 ? p.y.toExponential(1) : share(p.y)} of updates took longer than ${nanoseconds(p.x)}` : `${s.name}: ${share(p.y)} of updates near ${nanoseconds(p.x)}` })));
  const compared = data.baseline.stats[left]!;
  const opponent = data.baseline.stats[right]!;
  const at = (s: SubjectStats, q: (typeof QUANTILES)[number]): number => s.latency_ns[q];
  return (
    <section aria-labelledby="latency">
      <h2 id="latency">One update, from the median to the tail</h2>
      <div className="filters">
        <Choice label="Baseline" value={left} options={names.map((n) => [n, SUBJECTS[n]!.name] as const)} onChange={setLeft} />
        <Choice label="Compared with" value={right} options={names.map((n) => [n, SUBJECTS[n]!.name] as const)} onChange={setRight} />
        <Segments label="Shape" value={shape} options={[{ value: 'histogram', label: 'Histogram' }, { value: 'cdf', label: 'Share slower than' }]} onChange={setShape} />
      </div>
      <Chart title={left === right ? `${left} alone` : at(opponent, 'p99') < at(compared, 'p99') ? `${right} is faster than ${left} at p99` : `${left} is faster than ${right} at p99`} summary={`p99 is ${nanoseconds(at(compared, 'p99'))} for ${left} and ${nanoseconds(at(opponent, 'p99'))} for ${right}. Every update was timed on its own; ${nanoseconds(data.calibration.empty_bracket_ns)} of each value is the timer.`}
        keys={shown.map((n) => ({ name: SUBJECTS[n]!.name, mark: <path d="M0 6h20" stroke={`var(--${SUBJECTS[n]!.colour})`} strokeWidth="2.5" strokeDasharray={SUBJECTS[n]!.dash} /> }))}
        table={{ head: ['Quantile', ...shown], rows: QUANTILES.map((q) => [q, ...shown.map((n) => nanoseconds(at(data.baseline.stats[n]!, q)))]) }}>
        <Plot label={shape === 'cdf' ? 'Share of updates slower than a given time' : 'Histogram of update times'} points={points}
          x={{ label: 'time of one update, log scale', domain: [Math.min(...all.map((p) => p.x)) * 0.95, Math.max(...all.map((p) => p.x)) * 1.05], log: true, format: (n) => nanoseconds(n).replace('.0', '') }}
          y={shape === 'cdf' ? { label: 'share of updates slower, log scale', domain: [least, 1], log: true, format: (n) => (n >= 0.01 ? `${+(n * 100).toFixed(2)}%` : n.toExponential(0)), ticks: [1, 0.1, 0.01, 1e-3, 1e-4, 1e-5, 1e-6, 1e-7] } : { label: 'share of updates', domain: [0, highest], format: (n) => `${+(n * 100).toFixed(1)}%` }}>
          {(sx, sy, active, size) => (
            <>
              {series.map((s) => <path key={s.name} d={s.points.filter((p) => shape === 'histogram' || p.y >= least).map((p, i) => `${i ? 'L' : 'M'}${sx(p.x).toFixed(1)} ${sy(shape === 'cdf' ? Math.max(p.y, least) : p.y).toFixed(1)}`).join('')} fill="none" stroke={`var(--${SUBJECTS[s.name]!.colour})`} strokeWidth={2} strokeDasharray={SUBJECTS[s.name]!.dash} strokeLinejoin="round" />)}
              {active && <line className="axis" x1={sx(active.x)} x2={sx(active.x)} y1={20} y2={size.bottom} />}
            </>
          )}
        </Plot>
      </Chart>
      <Scroll label="Latency quantiles">
        <table>
          <caption>All ten blocks pooled, {whole(opponent.latency_samples)} timed updates per book</caption>
          <thead><tr><th scope="col">Book</th>{QUANTILES.map((q) => <th key={q} scope="col" className="num">{q}</th>)}<th scope="col" className="num">Updates per second</th><th scope="col" className="num">Memory</th><th scope="col" className="num">Time against B2</th></tr></thead>
          <tbody>{names.map((n) => { const s = data.baseline.stats[n]!; return <tr key={n} className={shown.includes(n) ? 'selected' : ''}><th scope="row">{SUBJECTS[n]!.name}</th>{QUANTILES.map((q) => <td key={q} className="num">{nanoseconds(s.latency_ns[q])}</td>)}<td className="num">{fixed(s.throughput_m_per_s, 1)} million</td><td className="num">{bytes(s.book_bytes)}</td><td className="num">{n === 'B2' ? 'reference' : ratio(s.vs_B2.throughput_time)}</td></tr>; })}</tbody>
        </table>
      </Scroll>
      <Provenance source={data.baseline.source}>Balanced workload, 50,000 live orders, one million updates per block. {data.machine.cpu_model}, governor {data.machine.governor}. Build: release, GCC. Excludes parsing, publication and networking.</Provenance>
    </section>
  );
}

const TAIL = ['p50', 'p75', 'p90', 'p95', 'p99', 'p99.9', 'p99.99', 'max'] as const;
/** The ones drawn; the table has all. */
const DRAWN = ['p50', 'p95', 'p99', 'p99.9', 'p99.99', 'max'] as const;
const SERVED = { engine: { name: 'engine', colour: 's1' }, hand: { name: 'engine with the hand-written book', colour: 's3', dash: '8 4' }, control: { name: 'the same schedule without an engine', colour: 's2', dash: '2 3' } } as const;
function Tail({ data }: { data: Summary }) {
  const t = data.tail;
  const names = Object.keys(SERVED) as (keyof typeof SERVED)[];
  const limits = DRAWN.flatMap((q, i) => (q in t.limit_ns ? [{ i, ns: t.limit_ns[q as keyof typeof t.limit_ns] }] : []));
  const points = names.flatMap((n) => DRAWN.map((q, i) => ({ x: i, y: t.subjects[n][q], readout: `${SERVED[n].name}, ${q}: ${nanoseconds(t.subjects[n][q])}` })));
  const ys = [...points.map((p) => p.y), ...limits.map((l) => l.ns)];
  return (
    <section aria-labelledby="tail">
      <h2 id="tail">The slowest messages at half load</h2>
      <Chart title={`p99.9 is ${nanoseconds(t.subjects.engine['p99.9'])} against a limit of ${nanoseconds(t.limit_ns['p99.9'])}: ${t.verdict.toLowerCase()}`} summary={`From planned arrival to published view, waiting included. ${fixed(t.causes.inside + t.causes.outside, 0)}% of the messages later than 10 µs waited for a moment of at least 5 µs without progress. The same schedule without an engine has such moments and misses the limit too, with ${nanoseconds(t.subjects.control['p99.9'])}.`}
        keys={[...names.map((n) => ({ name: SERVED[n].name, mark: <path d="M0 6h20" stroke={`var(--${SERVED[n].colour})`} strokeWidth="2.5" strokeDasharray={'dash' in SERVED[n] ? (SERVED[n] as { dash: string }).dash : undefined} /> })), { name: 'limit', mark: <path d="M2 6h16" stroke="var(--text)" strokeWidth="3" /> }]}
        table={{ head: ['Quantile', ...names.map((n) => SERVED[n].name), 'limit'], rows: TAIL.map((q) => [q, ...names.map((n) => nanoseconds(t.subjects[n][q])), q in t.limit_ns ? nanoseconds(t.limit_ns[q as keyof typeof t.limit_ns]) : 'none']) }}>
        <Plot label="Latency by quantile" points={points} height={320} x={{ label: 'percentile of the messages', domain: [-0.4, DRAWN.length - 0.6], ticks: DRAWN.map((_, i) => i), format: (i) => DRAWN[i]!.replace('p', '') }} y={{ label: 'latency, log scale', domain: [Math.min(...ys) * 0.7, Math.max(...ys) * 1.5], log: true, format: (n) => nanoseconds(n).replace('.0', '') }}>
          {(sx, sy) => (
            <>
              {names.map((n) => <path key={n} d={DRAWN.map((q, i) => `${i ? 'L' : 'M'}${sx(i)} ${sy(t.subjects[n][q])}`).join('')} fill="none" stroke={`var(--${SERVED[n].colour})`} strokeWidth={2} strokeDasharray={'dash' in SERVED[n] ? (SERVED[n] as { dash: string }).dash : undefined} />)}
              {limits.map((l) => <line key={l.i} x1={sx(l.i - 0.32)} x2={sx(l.i + 0.32)} y1={sy(l.ns)} y2={sy(l.ns)} stroke="var(--text)" strokeWidth={3} />)}
            </>
          )}
        </Plot>
      </Chart>
      <Provenance source={t.source}>Twelve blocks of ten million messages per subject, {fixed(t.rate / 1e6, 2)} million messages per second, medians over blocks.</Provenance>
    </section>
  );
}

const TARGETS = { safe: 'Never reliably slower than the stock ladder by more than 5%', useful: 'Faster than the strongest baseline on familiar kinds', better_than_before: 'Better than the first rule on unfamiliar kinds', regret: 'Median loss against the best layout at most 5%' } as const;
const GROUP = { within: 'familiar kind', beyond: 'unfamiliar kind', known: 'failed the first rule' } as const;
function SecondRule({ data }: { data: Summary }) {
  const [objective, setObjective] = useState<Objective>('throughput');
  const g = data.generalization;
  const rows = Object.entries(g.regimes).map(([k, x]) => { const o = x.objectives[objective]; return { name: words(k), note: `${GROUP[x.group]}, ${o.layout}`, ...o.ratio, o, group: x.group, readout: `${words(k)}: ${ratio(o.ratio)} of the time of ${o.opponent}, layout ${o.layout}` }; });
  const faster = rows.filter((r) => r.ci95[1] < 1).length;
  const slower = rows.filter((r) => r.ci95[0] > 1).length;
  return (
    <section aria-labelledby="second-rule">
      <h2 id="second-rule">The second rule, on 24 new kinds of session</h2>
      <p>The first rule failed on unfamiliar workloads, so a second one was frozen and tested once on sessions drawn after it.</p>
      <Scroll label="Targets of the second rule">
        <table>
          <thead><tr><th scope="col">Target</th><th scope="col">Time per update</th><th scope="col">p99</th></tr></thead>
          <tbody>{(Object.keys(TARGETS) as (keyof typeof TARGETS)[]).map((k) => <tr key={k}><th scope="row">{TARGETS[k]}</th><td><Verdict of={g.targets.throughput[k]} /></td><td><Verdict of={g.targets.p99[k]} /></td></tr>)}</tbody>
        </table>
      </Scroll>
      <Segments label="Goal of the second rule" value={objective} options={[{ value: 'throughput', label: 'Time per update' }, { value: 'p99', label: 'p99' }]} onChange={setObjective} />
      <Chart title={`Faster in ${faster}, slower in ${slower}, open in ${rows.length - faster - slower} of ${rows.length} sessions`} summary="Against the strongest baseline that fits the same memory, chosen with hindsight." keys={INTERVAL_KEYS}
        table={{ head: ['Session', 'Kind', 'Layout', 'Opponent', 'Ratio (95% interval)'], rows: rows.map((r) => [r.name, GROUP[r.group], r.o.layout, r.o.opponent, ratio(r)]) }}>
        <Intervals label="Second rule against the strongest baseline" axis="time relative to the baseline, log scale" rows={rows} />
      </Chart>
      <Provenance source={g.source}>Ten paired trials per session, 500,000 updates each.</Provenance>
    </section>
  );
}

const COUNTED = [['cycles', 'Cycles'], ['instructions', 'Instructions'], ['branch-misses', 'Branch misses'], ['L1-dcache-load-misses', 'L1 misses'], ['LLC-load-misses', 'Last-level misses']] as const;
const COUNTED_WHOLE = [...COUNTED, ['L1-icache-load-misses', 'Instruction misses']] as const;
function Counters({ data }: { data: Summary }) {
  const count = (n: number): string => (n >= 100 ? fixed(n, 0) : n >= 0.1 ? fixed(n, 2) : fixed(n, 4));
  const complete = data.engine_counters;
  return (
    <section aria-labelledby="counters">
      <h2 id="counters">What the processor counted</h2>
      <p>Events per update, the hand-written ladder first and the searched layout after it. Counted by the hardware over whole native runs, unlike the memory inspector, which infers.</p>
      <Scroll label="Hardware counters per update">
        <table>
          <thead><tr><th scope="col">Workload</th><th scope="col">Layout</th>{COUNTED.map(([k, name]) => <th key={k} scope="col" className="num">{name}</th>)}<th scope="col" className="num">Cycle ratio</th></tr></thead>
          <tbody>{Object.entries(data.counters.regimes).map(([k, r]) => <tr key={k}><th scope="row">{words(k)}</th><td>{r.layout}</td>{COUNTED.map(([e]) => <td key={e} className="num">{count(r.events.B2![e]!)} → {count(r.events[r.layout]![e]!)}</td>)}<td className="num">{ratio(r.cycles)}</td></tr>)}</tbody>
        </table>
      </Scroll>
      <Provenance source={data.counters.source}>Medians over ten blocks. The searched layouts use huge pages and prefetching, the ladder neither.</Provenance>
      <h3>One message through the whole engine</h3>
      <p>From datagram to published view. A datagram with several messages publishes the view once for all of them.</p>
      <Scroll label="Hardware counters per message">
        <table>
          <thead><tr><th scope="col">Book</th><th scope="col" className="num">Per datagram</th>{COUNTED_WHOLE.map(([k, name]) => <th key={k} scope="col" className="num">{name}</th>)}</tr></thead>
          <tbody>{(['engine', 'hand'] as const).flatMap((b) => Object.entries(complete.per_message[b]).map(([n, events]) => <tr key={b + n}><th scope="row">{b === 'engine' ? 'Engine' : 'Hand-written'}</th><td className="num">{n}</td>{COUNTED_WHOLE.map(([e]) => <td key={e} className="num">{count(events[e]!)}</td>)}</tr>))}</tbody>
        </table>
      </Scroll>
      <Provenance source={complete.source}>Medians over ten blocks. Cycles of the engine against the hand-written book: {ratio(complete.cycles_engine_vs_hand['1']!)} at one message per datagram.</Provenance>
    </section>
  );
}

function Engine({ data }: { data: Summary }) {
  const s = Object.entries(data.engine.scaling).map(([n, v]) => ({ n: Number(n), ...v }));
  const most = Math.max(...s.map((x) => x.n));
  const io = data.io;
  return (
    <section aria-labelledby="engine-costs">
      <h2 id="engine-costs">More cores, the disk and the socket</h2>
      <div className="split">
        <Chart title={`${most} partitions do ${fixed(s.at(-1)!.speedup.ratio, 2)} times the work of one`} summary="Each partition has a core and shares nothing. The dashed line is perfect scaling."
          keys={[{ name: 'measured', mark: <circle cx="10" cy="6" r="5" fill="var(--s1)" /> }, { name: 'target', mark: <path d="M2 6h16" stroke="var(--text)" strokeWidth="3" /> }]}
          table={{ head: ['Partitions', 'Messages per second', 'Speedup (95% interval)', 'Target'], rows: s.map((x) => [x.n, whole(x.messages_per_s), ratio(x.speedup), x.target ?? 'reference']) }}>
          <Plot label="Speedup by partitions" height={260} points={s.map((x) => ({ x: x.n, y: x.speedup.ratio, readout: `${x.n} ${x.n === 1 ? 'partition' : 'partitions'}: ${ratio(x.speedup)} times one, ${fixed(x.messages_per_s / 1e6, 1)} million messages per second` }))} x={{ label: 'partitions', domain: [0.7, most + 0.3], ticks: s.map((x) => x.n), format: String }} y={{ label: 'times one partition', domain: [0, most], format: String }}>
            {(sx, sy) => <><line className="reference" x1={sx(1)} y1={sy(1)} x2={sx(most)} y2={sy(most)} /><path d={s.map((x, i) => `${i ? 'L' : 'M'}${sx(x.n)} ${sy(x.speedup.ratio)}`).join('')} stroke="var(--s1)" strokeWidth={2} fill="none" />{s.map((x) => <g key={x.n}><circle cx={sx(x.n)} cy={sy(x.speedup.ratio)} r={5} fill="var(--s1)" />{x.target && <line x1={sx(x.n) - 12} x2={sx(x.n) + 12} y1={sy(x.target)} y2={sy(x.target)} stroke="var(--text)" strokeWidth={3} />}</g>)}</>}
          </Plot>
        </Chart>
        <div>
          <Scroll label="Journal and receiving">
            <table>
              <caption>Two ways of doing the same thing</caption>
              <thead><tr><th scope="col">Cost</th><th scope="col" className="num">Simple way</th><th scope="col" className="num">Other way</th></tr></thead>
              <tbody>
                <tr><th scope="row">Longest wait to record an input, disk on a second thread</th><td className="num">{nanoseconds(io.journal.append_max_ns.direct)}</td><td className="num">{nanoseconds(io.journal.append_max_ns.ring)}</td></tr>
                <tr><th scope="row">Median until a commit is safe, disk on a second thread</th><td className="num">{nanoseconds(io.journal.durable_p50_ns.direct)}</td><td className="num">{nanoseconds(io.journal.durable_p50_ns.ring)}</td></tr>
                {Object.entries(io.receive.ns_per_datagram).map(([n, x]) => <tr key={n}><th scope="row">Packet with {n} waiting, many per system call</th><td className="num">{nanoseconds(x.single)}</td><td className="num">{nanoseconds(x.batch)}</td></tr>)}
              </tbody>
            </table>
          </Scroll>
          <p className="small">The second thread for the disk was adopted. It hides the drive&rsquo;s pauses, not a drive that is too slow for the feed. Receiving many packets per call was not, because it costs more when one packet waits, which is the usual case.</p>
          <Provenance source={io.source} />
        </div>
      </div>
      <Provenance source={data.engine.source}>Scaling: ten paired blocks. </Provenance>
    </section>
  );
}

function Spread({ runs, data }: { runs: Runs; data: Summary }) {
  const trials = runs.trials.filter((t) => t.mode === 'throughput');
  const names = Object.keys(data.baseline.stats);
  const ys = trials.map((t) => t.ns_per_event!);
  const points = trials.map((t) => ({ x: t.block + 1, y: t.ns_per_event!, subject: t.subject, readout: `${t.subject}, block ${t.block + 1}, run ${t.position + 1} of the block: ${nanoseconds(t.ns_per_event!)} per update` }));
  return (
    <section aria-labelledby="spread">
      <h2 id="spread">Every run, not only the median</h2>
      <Chart title="Time per update in each block" summary="Each block runs all books once in random order, so a slow moment of the machine hits all of them. Ratios are taken within a block."
        keys={names.map((n) => ({ name: SUBJECTS[n]!.name, mark: n === 'B0' ? <rect x="5" y="1" width="10" height="10" fill="var(--s2)" /> : n === 'B1' ? <path d="M10 0l6 6-6 6-6-6z" fill="var(--s3)" /> : <circle cx="10" cy="6" r="5" fill="var(--s1)" /> }))}
        table={{ head: ['Block', ...names], rows: [...new Set(trials.map((t) => t.block))].map((b) => [b + 1, ...names.map((n) => { const t = trials.find((x) => x.block === b && x.subject === n); return t ? fixed(t.ns_per_event!, 1) : 'unavailable'; })]) }}>
        <Plot label="Time per update by block" points={points} x={{ label: 'block', domain: [0.5, Math.max(...trials.map((t) => t.block)) + 1.5], format: String, ticks: [...new Set(trials.map((t) => t.block + 1))] }} y={{ label: 'ns per update, log scale', domain: [Math.min(...ys) * 0.85, Math.max(...ys) * 1.15], log: true, format: (n) => whole(n) }}>
          {(sx, sy) => points.map((p, i) => { const [x, y] = [sx(p.x), sy(p.y)]; return p.subject === 'B0' ? <rect key={i} x={x - 4} y={y - 4} width={8} height={8} fill="var(--s2)" /> : p.subject === 'B1' ? <path key={i} d={`M${x} ${y - 6}l6 6-6 6-6-6z`} fill="var(--s3)" /> : <circle key={i} cx={x} cy={y} r={4.5} fill="var(--s1)" />; })}
        </Plot>
      </Chart>
    </section>
  );
}

function Frontier({ runs }: { runs: Runs }) {
  const [regime, setRegime] = useState(Object.keys(runs.pareto.regimes)[0]!);
  const list = [...runs.pareto.regimes[regime]!].sort((a, b) => a.book_bytes - b.book_bytes);
  let best = Infinity;
  const frontier = list.filter((p) => (p.ns_per_event < best ? ((best = p.ns_per_event), true) : false));
  const points = list.map((p) => ({ x: p.book_bytes, y: p.ns_per_event, id: p.layout, readout: `${p.layout}: ${nanoseconds(p.ns_per_event)} per update, ${bytes(p.book_bytes)}, p99 ${nanoseconds(p.p99_ns)}` }));
  const xs = points.map((p) => p.x);
  const ys = points.map((p) => p.y);
  return (
    <section aria-labelledby="frontier">
      <h2 id="frontier">Speed bought with memory</h2>
      <Choice label="Workload" value={regime} options={Object.keys(runs.pareto.regimes).map((k) => [k, words(k)] as const)} onChange={setRegime} />
      <Chart title={`${frontier.length === 1 ? 'One layout is' : `${frontier.length} layouts are`} worth choosing for ${words(regime)}`} summary="On the line, less time costs more memory. Every other finalist is beaten on both by a layout on the line, or was kept for its tail."
        keys={[{ name: 'on the frontier', mark: <circle cx="10" cy="6" r="5" fill="var(--s1)" /> }, { name: 'other finalist', mark: <circle cx="10" cy="6" r="4" fill="none" stroke="var(--muted)" strokeWidth="2" /> }]}
        table={{ head: ['Layout', 'ns per update', 'p99, ns', 'Memory'], rows: list.map((p) => [p.layout, fixed(p.ns_per_event, 1), fixed(p.p99_ns, 0), bytes(p.book_bytes)]) }}>
        <Plot label="Memory against time per update" points={points} onPick={(i) => choose({ layout: points[i]!.id })} x={memoryAxis(xs)} y={{ label: 'ns per update', domain: [0, Math.max(...ys) * 1.1], format: (n) => whole(n) }}>
          {(sx, sy) => (
            <>
              <path d={frontier.map((p, i) => (i ? `H${sx(p.book_bytes)}V${sy(p.ns_per_event)}` : `M${sx(p.book_bytes)} ${sy(p.ns_per_event)}`)).join('')} fill="none" stroke="var(--s1)" strokeWidth={2} />
              {list.map((p) => <circle key={p.layout} cx={sx(p.book_bytes)} cy={sy(p.ns_per_event)} r={5} fill={frontier.includes(p) ? 'var(--s1)' : 'var(--canvas)'} stroke={frontier.includes(p) ? 'var(--canvas)' : 'var(--muted)'} strokeWidth={2} />)}
            </>
          )}
        </Plot>
      </Chart>
      <p className="source">Validation sessions, selection {runs.pareto.selection}, frozen {date(runs.pareto.frozen_utc)}. <code>evidence/P07/frozen.json</code></p>
    </section>
  );
}

const FILES = [['histogram.csv', 'every timed update, binned'], ['outcomes.csv', 'every run'], ['manifest.json', 'builds, machine, seeds and hashes'], ['protocol.json', 'rules fixed before the run'], ['commands.txt', 'exact commands'], ['environment.redacted.json', 'machine state'], ['reproduce.sh', 'repeats the campaign'], ['checksums.sha256.txt', 'hashes of these files']] as const;

export default function EvidenceLab() {
  const summary = useData('summary');
  const runs = useData('runs');
  const mode = useStore(settings, (s) => s.mode);
  return (
    <>
      <header><h1>Evidence lab</h1><p>Each comparison with its spread, its uncertainty, and the files to repeat it.</p></header>
      {mode === 'explore' && <Notice title="These are recorded native measurements" actions={<button onClick={() => choose({ mode: 'native' })}>Switch to measured native runs</button>}>A browser cannot produce comparable timings, so nothing here changes with the session you explore.</Notice>}
      <Ready from={summary} what="The results" height={1400}>
        {(data) => (
          <>
            <Contents items={[['holdout', 'Final test'], ['second-rule', 'Second rule'], ['tail', 'Slowest messages'], ['latency', 'One update'], ['counters', 'Processor counters'], ['engine-costs', 'Cores, disk, socket'], ['spread', 'Every run'], ['frontier', 'Speed and memory'], ['files', 'Files']]} />
            <Holdout data={data} />
            <SecondRule data={data} />
            <Tail data={data} />
            <Ready from={runs} what="The single runs" height={900}>{(r) => <><Latency data={data} runs={r} /><Counters data={data} /><Engine data={data} /><Spread runs={r} data={data} /><Frontier runs={r} /></>}</Ready>
            <section aria-labelledby="files">
              <h2 id="files">Take the data with you</h2>
              <p>Campaign <code>{data.baseline.campaign}</code>. Repeat it on another machine; the ratios should be close, the nanoseconds will not be.</p>
              <ul className="rows">{FILES.map(([f, what]) => <li key={f}><a href={`evidence/baseline-w2/${f}`} download>{f}</a> <span className="small muted">{what}</span></li>)}</ul>
            </section>
            <Inspector>
              <h3>Test machine</h3>
              <Facts rows={[['Processor', data.machine.cpu_model], ['Caches', Object.entries(data.machine.caches).map(([k, v]) => `${k} ${v}`).join(', ')], ['Kernel', data.machine.kernel], ['Governor', data.machine.governor], ['Counters', 'read for whole runs of the books and the engine'], ['Data', 'synthetic']]} />
              <p className="small muted">Results of other processors are not estimated from this one.</p>
            </Inspector>
          </>
        )}
      </Ready>
    </>
  );
}

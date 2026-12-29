import { useEffect, useMemo, useRef, useState } from 'react';
import { type Layouts, type Objective, type Race, type RaceRegime, useData } from '../lib/data';
import { ask, failureOf } from '../lib/engine';
import { bytes, fixed, nanoseconds, ratio, whole, words } from '../lib/format';
import { useSession } from '../lib/session';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Choice, Facts, Failed, Figures, Inspector, Meter, Notice, Provenance, Ready, Scroll, Segments } from '../ui/kit';
import { Jobs, LiveNote } from '../ui/live';
import { Chart, INTERVAL_KEYS, Intervals, Plot, memoryAxis } from '../ui/plot';
import { SessionFilter } from '../ui/session';

const STAGES = ['All layouts', 'Eligible', 'Screened', 'Semifinal', 'Final', 'Winner'];
const policyText = (layouts: Layouts, id: string): string => layouts.layouts.find((l) => l.id === id)?.policy.join(', ') ?? 'unknown';

function count(r: RaceRegime, stage: number): number {
  const a = r.accounting.level3;
  return [a.valid, a.eligible, a.screened, a.semifinalists, a.finalists, 1][stage]!;
}

function Replay({ race, layouts }: { race: Race; layouts: Layouts }) {
  const [regime, setRegime] = useState(Object.keys(race.regimes)[0]!);
  const [objective, setObjective] = useState<Objective>('throughput');
  const [stage, setStage] = useState(STAGES.length - 1);
  const [playing, setPlaying] = useState(false);
  const layout = useStore(settings, (s) => s.layout);
  const r = race.regimes[regime]!;
  const selected = r.selected[objective];
  const column = objective === 'throughput' ? 0 : 1;
  useEffect(() => {
    if (!playing) return;
    if (stage === STAGES.length - 1) return setPlaying(false);
    const timer = setTimeout(() => setStage(stage + 1), 1200);
    return () => clearTimeout(timer);
  }, [playing, stage]);
  const alive = useMemo(() => {
    const all = Object.keys(r.screen.level3);
    return new Set(stage <= 2 ? all : stage === 3 ? r.semifinalists : stage === 4 ? Object.keys(r.finalists) : [selected.winner]);
  }, [r, stage, selected]);
  const points = Object.entries(r.screen.level3).map(([id, m]) => ({ id, x: m[2], y: m[column]!, readout: `${id}: ${nanoseconds(m[0])} per update, p99 ${nanoseconds(m[1])}, ${bytes(m[2])}. ${policyText(layouts, id)}.` }));
  const xs = points.map((p) => p.x);
  const ys = points.map((p) => p.y);
  const predicted = r.predicted_ns ? Object.entries(r.predicted_ns).filter(([id]) => r.screen.level3[id]).map(([id, ns]) => ({ id, x: ns, y: r.screen.level3[id]![0], readout: `${id}: predicted ${nanoseconds(ns)}, measured ${nanoseconds(r.screen.level3[id]![0])}` })) : null;
  const close = Object.entries(selected.against_leader).sort((a, b) => a[1].ratio - b[1].ratio);
  return (
    <>
      <div className="filters">
        <Choice label="Workload" value={regime} options={Object.keys(race.regimes).map((k) => [k, words(k)] as const)} onChange={setRegime} />
        <Segments label="Goal" value={objective} options={[{ value: 'throughput', label: 'Time per update' }, { value: 'p99', label: 'p99' }]} onChange={setObjective} />
      </div>
      <section aria-labelledby="stages">
        <h2 id="stages">From {whole(count(r, 0))} layouts to one</h2>
        <p className="small muted">Replayed from a finished native campaign. Nothing runs while you watch.</p>
        <div className="actions">
          <button className="primary" onClick={() => { if (!playing && stage === STAGES.length - 1) setStage(0); setPlaying(!playing); }}>{playing ? 'Pause' : 'Replay the race'}</button>
          <Segments label="Stage" value={String(stage)} options={STAGES.map((s, i) => ({ value: String(i), label: `${s} ${whole(count(r, i))}` }))} onChange={(v) => { setPlaying(false); setStage(Number(v)); }} />
        </div>
        <Chart title={`${STAGES[stage]}: ${whole(count(r, stage))}`} summary={stage < 2 ? `${Object.entries(r.accounting.level3.ineligible).map(([k, n]) => `${whole(n)} do not fit (${words(k)})`).join(', ') || 'Every layout fits the memory budget'}. Only eligible layouts were measured and drawn.` : `${selected.winner} wins on ${objective === 'throughput' ? 'time per update' : 'p99'} in the ${words(regime)} workload.`}
          table={{ head: ['Layout', 'ns per update', 'p99, ns', 'Memory'], rows: [...points].sort((a, b) => a.y - b.y).slice(0, 25).map((p) => { const m = r.screen.level3[p.id]!; return [p.id, fixed(m[0], 1), fixed(m[1], 0), bytes(m[2])]; }) }}
          keys={[{ name: 'still in the race', mark: <circle cx="10" cy="6" r="5" fill="var(--s1)" /> }, { name: 'out', mark: <circle cx="10" cy="6" r="4" fill="none" stroke="var(--muted)" strokeWidth="1.5" /> }]}>
          <Plot label={`Memory against ${objective === 'throughput' ? 'time per update' : 'p99'} for ${points.length} layouts`} points={points} onPick={(i) => choose({ layout: points[i]!.id })}
            x={memoryAxis(xs)} y={{ label: objective === 'throughput' ? 'ns per update, screening round' : 'p99 in ns, screening round', domain: [Math.min(...ys) * 0.9, Math.max(...ys) * 1.05], log: true, format: (n) => whole(n) }}>
            {(sx, sy) => [...points].sort((a, b) => Number(alive.has(a.id)) - Number(alive.has(b.id))).map((p) => alive.has(p.id) ? <circle key={p.id} cx={sx(p.x)} cy={sy(p.y)} r={5} fill="var(--s1)" stroke="var(--canvas)" strokeWidth={2} /> : <circle key={p.id} cx={sx(p.x)} cy={sy(p.y)} r={3} fill="none" stroke="var(--muted)" opacity={0.6} />)}
          </Plot>
        </Chart>
        <Provenance source={race.source}>Screening: two passes of 100,000 events. Final: five paired blocks of 500,000 events. {whole(race.runs.executed)} native processes ran.</Provenance>
      </section>
      <section aria-labelledby="final">
        <h2 id="final">The final</h2>
        <Chart title={`Finalists against ${selected.leader}`} summary={`${selected.winner} was selected. ${selected.tied.length > 1 ? `${selected.tied.join(' and ')} could not be told apart, so the one with less memory won.` : 'No other finalist came within the uncertainty.'}`} keys={INTERVAL_KEYS}
          table={{ head: ['Layout', 'Time ratio (95% interval)', 'Pairs'], rows: close.map(([id, x]) => [id, ratio(x), x.n]) }}>
          <Intervals label={`Finalists relative to ${selected.leader}`} axis={`time relative to ${selected.leader}, log scale`} rows={close.map(([id, x]) => ({ name: id, ...x, readout: `${id}: ${ratio(x)} of the leader's time` }))} />
        </Chart>
        <p className="small">Against the hand-written ladder: {ratio(selected.vs_B2)} of its time as written, {ratio(selected.vs_tuned_B2)} with its best page and prefetch settings.</p>
      </section>
      <section aria-labelledby="winners">
        <h2 id="winners">Another workload, another winner</h2>
        <Chart title={`${new Set(Object.values(race.regimes).map((x) => x.selected[objective].winner)).size} different winners in ${Object.keys(race.regimes).length} workloads`} summary="The winner of each race against the hand-written ladder at its best page and prefetch settings. These are the sessions the choice was made on; the evidence lab has the final test." keys={INTERVAL_KEYS}
          table={{ head: ['Workload', 'Winner', 'Choices', 'Ratio (95% interval)'], rows: Object.entries(race.regimes).map(([k, x]) => [words(k), x.selected[objective].winner, policyText(layouts, x.selected[objective].winner), ratio(x.selected[objective].vs_tuned_B2)]) }}>
          <Intervals label="Winners by workload against the hand-written ladder" axis="time relative to the ladder, log scale" rows={Object.entries(race.regimes).map(([k, x]) => ({ name: words(k), note: x.selected[objective].winner, ...x.selected[objective].vs_tuned_B2, readout: `${words(k)}: ${x.selected[objective].winner}, ${ratio(x.selected[objective].vs_tuned_B2)}` }))} />
        </Chart>
      </section>
      <section aria-labelledby="model">
        <h2 id="model">Did the cost model help?</h2>
        <Figures items={[{ label: 'Order agreement', value: fixed(r.model.spearman, 2), note: 'Spearman, 1 is perfect' }, { label: 'Mean error', value: `${fixed(r.model.mape_percent, 1)}%` }, { label: 'Loss if its first choice had been taken', value: `${fixed(r.model.regret_percent_model_top1, 1)}%`, note: 'against the best measured layout' }]} />
        {predicted ? (() => {
          const all = predicted.flatMap((p) => [p.x, p.y]);
          const domain: [number, number] = [Math.min(...all) * 0.9, Math.max(...all) * 1.1];
          return (
            <Chart title="Predicted against measured" summary="Points on the dashed line were predicted exactly. The race measures instead of trusting the model, so a wrong prediction costs time, not correctness."
              table={{ head: ['Layout', 'Predicted, ns', 'Measured, ns'], rows: [...predicted].sort((a, b) => a.x - b.x).slice(0, 25).map((p) => [p.id, fixed(p.x, 1), fixed(p.y, 1)]) }}>
              <Plot label="Predicted against measured time per update" points={predicted} x={{ label: 'predicted ns per update', domain, log: true, format: (n) => whole(n) }} y={{ label: 'measured ns per update', domain, log: true, format: (n) => whole(n) }}>
                {(sx, sy) => <><line className="reference" x1={sx(domain[0])} y1={sy(domain[0])} x2={sx(domain[1])} y2={sy(domain[1])} />{predicted.map((p) => <circle key={p.id} cx={sx(p.x)} cy={sy(p.y)} r={4} fill="var(--s3)" stroke="var(--canvas)" />)}</>}
              </Plot>
            </Chart>
          );
        })() : <Notice title="Predictions of single layouts are unavailable">Reason: this campaign recorded only the summary above.</Notice>}
        <Provenance source={race.training.source}>Trained on {whole(race.training.observations)} observations of other seeds.</Provenance>
      </section>
      <Inspector>
        <h3>{layout}</h3>
        <p className="small muted">Click a point to choose a layout.</p>
        <p className="small">{policyText(layouts, layout)}</p>
        {r.screen.level3[layout] ? <Facts rows={[['Workload', words(regime)], ['Time', nanoseconds(r.screen.level3[layout]![0])], ['p99', nanoseconds(r.screen.level3[layout]![1])], ['Memory', bytes(r.screen.level3[layout]![2])], ['Went out', layout === selected.winner ? 'never, it won' : layout in r.finalists ? 'in the final' : r.semifinalists.includes(layout) ? 'in the semifinal' : 'after screening']]} /> : <p className="small">Not measured for {words(regime)}: over the memory budget, impossible, or without an order queue.</p>}
        <div className="actions"><button onClick={() => choose({ screen: 'layouts' })}>Open in the studio</button></div>
      </Inspector>
    </>
  );
}

/** The eight layouts of the first comparison, timed in this browser. Stopping keeps finished rounds. */
function BrowserRace({ layouts }: { layouts: Layouts }) {
  const summary = useData('summary');
  return <Ready from={summary} what="The session settings" height={480}>{(data) => <><SessionFilter data={data} /><Rounds layouts={layouts} data={data} /></>}</Ready>;
}
function Rounds({ layouts, data }: { layouts: Layouts; data: Parameters<typeof useSession>[0] }) {
  const ROUNDS = 5;
  const session = useSession(data);
  const path = session.data?.path ?? '';
  const [results, setResults] = useState<Record<string, number[]>>({});
  const [running, setRunning] = useState(false);
  const [failure, setFailure] = useState<ReturnType<typeof failureOf> | null>(null);
  const stop = useRef(false);
  const kernels = layouts.eight.map((id) => layouts.layouts.find((l) => l.id === id)!);
  useEffect(() => {
    setResults({});
    stop.current = true;
    return () => { stop.current = true; };
  }, [path]);
  const done = Object.values(results).reduce((n, r) => n + r.length, 0);
  const total = kernels.length * ROUNDS;
  const run = async (): Promise<void> => {
    stop.current = false;
    setRunning(true);
    setFailure(null);
    const all = structuredClone(results);
    try {
      for (let round = 0; round < ROUNDS; ++round) {
        // A different start in every round spreads slow moments of the browser over all layouts.
        for (let i = 0; i < kernels.length; ++i) {
          const k = kernels[(i + round * 3) % kernels.length]!;
          if ((all[k.id]?.length ?? 0) > round) continue;
          if (stop.current) return;
          const x = await ask<{ pass_ns: number[]; measured: number }>(`kernel name=${k.code} trace=${path} reps=3`);
          if (stop.current) return;
          (all[k.id] ??= []).push(Math.min(...x.pass_ns) / x.measured);
          setResults(structuredClone(all));
        }
      }
    } catch (e) {
      setFailure(failureOf(e));
    } finally {
      setRunning(false);
    }
  };
  const median = (v: number[] | undefined): number | null => (v?.length ? [...v].sort((a, b) => a - b)[Math.floor(v.length / 2)]! : null);
  const best = Math.min(...kernels.map((k) => median(results[k.id]) ?? Infinity));
  return (
    <section aria-labelledby="browser-race">
      <h2 id="browser-race">Race eight layouts in this browser</h2>
      <Notice title="Browser timings stay in the browser">They depend on this device and its timer and say nothing about the native ranking. Every run is checked against the reference book.</Notice>
      <Ready from={session} what="The session" height={400}>
        {() => (
          <>
            <div className="actions">
              {running ? <button onClick={() => { stop.current = true; }}>Stop</button> : <button className="primary" disabled={done === total} onClick={() => void run()}>{done === 0 ? 'Start' : done === total ? 'Finished' : `Resume after ${done} of ${total}`}</button>}
              <button disabled={running || done === 0} onClick={() => setResults({})}>Clear</button>
            </div>
            <Meter value={done / total} label="Progress of the race" />
            {failure && <Failed failure={failure} what="The race stopped" retry={() => void run()} />}
            <Scroll label="Browser race">
              <table>
                <thead><tr><th scope="col">Layout</th><th scope="col">Choices</th><th scope="col" className="num">Rounds</th><th scope="col" className="num">Median, ns per event</th></tr></thead>
                <tbody>{kernels.map((k) => { const m = median(results[k.id]); return <tr key={k.id}><th scope="row">{k.id}</th><td>{k.policy.slice(0, 5).join(', ')}</td><td className="num">{results[k.id]?.length ?? 0} of {ROUNDS}</td><td className="num">{m === null ? <span className="muted">not run</span> : <>{fixed(m, 0)}{m === best && done === total ? ' ◂ lowest' : ''}</>}</td></tr>; })}</tbody>
              </table>
            </Scroll>
          </>
        )}
      </Ready>
    </section>
  );
}

export default function SearchRace() {
  const mode = useStore(settings, (s) => s.mode);
  const layouts = useData('layouts');
  const race = useData('race');
  const summary = useData('summary');
  return (
    <>
      <header><h1>Search race</h1><p>{mode === 'explore' ? 'Time a few layouts here, or switch to “Measured native runs” for the real campaign.' : 'Every eligible layout is measured. Weak ones leave early, and close ones meet in paired runs.'}</p></header>
      <Ready from={layouts} what="The layout registry" height={900}>
        {(l) => (mode === 'explore' ? <BrowserRace layouts={l} /> : (
          <>
            {mode === 'live' && <><Jobs mode="screen" />{summary.data && <LiveNote data={summary.data} />}</>}
            <Ready from={race} what="The race results" height={900}>{(r) => <Replay race={r} layouts={l} />}</Ready>
          </>
        ))}
      </Ready>
    </>
  );
}

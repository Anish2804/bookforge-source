import { useState } from 'react';
import { type Summary, useData } from '../lib/data';
import { fixed, nanoseconds, whole, words } from '../lib/format';
import { type Comparison, type Policy, compareWithClean, go, importArchive, record, recording } from '../lib/recording';
import { settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Choice, Failed, Field, Figures, Inspector, Notice, Provenance, Ready, Scroll, Segments, Whole, save } from '../ui/kit';
import { DEMO, LINE_B, PARTITIONS, POLICIES, STRATEGY, Stage, Strategies, StrategyDetail, causeText } from '../ui/stage';
import { Views } from '../ui/live';
import { useDemonstration } from './overview';

function Builder({ data, onRecord }: { data: Summary; onRecord: (faults: string[]) => void }) {
  const [preset, setPreset] = useState('demo');
  const [partition, setPartition] = useState<'0' | '1'>('0');
  const [line, setLine] = useState<'a' | 'b' | 'ab'>('ab');
  const [first, setFirst] = useState(4200);
  const [count, setCount] = useState(12);
  const [answers, setAnswers] = useState<'yes' | 'one' | 'no'>('yes');
  const last = partition === '0' ? 12404 : 6202;
  const custom = [`lose:${partition}:${line}:${first}:${count}`, ...(answers === 'yes' ? [] : [`dropreq:${partition}:${answers === 'one' ? 1 : 9}`])];
  const faults = preset === 'custom' ? custom : preset === 'demo' ? DEMO.faults : preset === 'line-b' ? LINE_B.faults : data.scenarios[preset]!;
  const wrong = preset === 'custom' && first + count - 1 > last ? `Partition ${PARTITIONS[Number(partition)]} publishes ${whole(last)} messages. Choose an earlier or shorter loss.` : null;
  const options = [['demo', DEMO.name], ['line-b', LINE_B.name], ['custom', 'My own loss'], ...Object.keys(data.scenarios).map((k) => [k, words(k.replaceAll('-', '_')).replace(/^./, (c) => c.toUpperCase())] as const)] as const;
  return (
    <form onSubmit={(e) => { e.preventDefault(); if (!wrong) onRecord(faults); }}>
      <div className="filters">
        <Choice label="Disturbance" value={preset} options={options} onChange={setPreset} />
        {preset === 'custom' && (
          <>
            <Choice label="Partition" value={partition} options={[['0', 'P, ALFA and BETA'], ['1', 'Q, GAMMA']]} onChange={setPartition} />
            <Choice label="Lost on" value={line} options={[['ab', 'both lines'], ['a', 'line A'], ['b', 'line B']]} onChange={setLine} />
            <Whole label="First lost message" value={first} min={1} max={last} onChange={setFirst} />
            <Whole label="Messages lost" value={count} min={1} max={2000} onChange={setCount} />
            <Choice label="Repair server" value={answers} options={[['yes', 'answers'], ['one', 'misses one request'], ['no', 'never answers']]} onChange={setAnswers} />
          </>
        )}
        <button className="primary" type="submit" disabled={wrong !== null}>Record this session</button>
      </div>
      {wrong && <p className="small bad" role="alert">{wrong}</p>}
      <p className="fine muted">Fault description: <code>{faults.join(' ') || 'none'}</code>. The native laboratory accepts the same text.</p>
    </form>
  );
}

function Incidents() {
  const transitions = useStore(recording, (r) => r.transitions);
  const view = useStore(recording, (r) => r.view);
  return (
    <section aria-labelledby="history">
      <h2 id="history">Why each state changed</h2>
      <Scroll label="State changes">
        <table>
          <thead><tr><th scope="col">Input</th><th scope="col" className="num">Time</th><th scope="col">Partition</th><th scope="col">Change</th><th scope="col">Reason</th><th scope="col" className="num">Next message</th></tr></thead>
          <tbody>
            {transitions.map((t, i) => (
              <tr key={i} aria-selected={view?.position === t.position}>
                <th scope="row"><button className="plain" onClick={() => void go(t.position)}>{whole(t.position)}</button></th>
                <td className="num">{fixed(t.at_ns / 1e6, 3)} ms</td><td>{PARTITIONS[t.partition]}</td><td>{t.from} → {t.to}</td><td>{causeText(t.cause)}</td><td className="num">{whole(t.next)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </Scroll>
    </section>
  );
}

/** How long each strategy was refused in this recording, under all four rules at once. */
function PauseCost() {
  const report = useStore(recording, (r) => r.report);
  if (!report) return <Notice title="Pause times are unavailable for an imported recording">They are computed while a session is simulated. Record a session above to see them.</Notice>;
  const names = Object.keys(report.policies.global);
  const blocked = (p: Policy, s: string): number => Object.values(report.policies[p][s]!.blocked_ns).reduce((a, b) => a + b, 0);
  return (
    <section aria-labelledby="cost">
      <h2 id="cost">What each pause rule costs here</h2>
      <p>A global rule stops everyone while any feed is incomplete. A selective rule stops only those who use it. The rolling strategy also needs its trades, which a repaired book alone does not bring back.</p>
      <Scroll label="Paused time by strategy and rule">
        <table>
          <caption>Paused time in this recording</caption>
          <thead><tr><th scope="col">Strategy</th>{POLICIES.map(([p, name]) => <th key={p} scope="col" className="num">{name}</th>)}</tr></thead>
          <tbody>{names.map((s) => <tr key={s}><th scope="row">{STRATEGY[s] ?? words(s)}</th>{POLICIES.map(([p]) => <td key={p} className="num">{blocked(p, s) === 0 ? 'none' : `${fixed(blocked(p, s) / 1e6, 2)} ms`}</td>)}</tr>)}</tbody>
        </table>
      </Scroll>
      <div className="actions"><button onClick={() => save(new Blob([JSON.stringify(report, null, 1)], { type: 'application/json' }), 'recovery-report.json')}>Save the report of this run</button></div>
    </section>
  );
}

function Explore({ data }: { data: Summary }) {
  useDemonstration(data.instrument);
  const [partition, setPartition] = useState<'0' | '1'>('0');
  const [policy, setPolicy] = useState<Policy>('dependent_history');
  const [selected, setSelected] = useState<string>('alfa_executions');
  const [comparison, setComparison] = useState<Comparison | null>(null);
  const [comparing, setComparing] = useState(false);
  const view = useStore(recording, (r) => r.view);
  const phase = useStore(recording, (r) => r.phase);
  const failure = useStore(recording, (r) => r.failure);
  const compare = async (): Promise<void> => {
    setComparing(true);
    setComparison(await compareWithClean(Number(partition)));
    setComparing(false);
  };
  return (
    <>
      <section aria-label="Session">
        <Builder data={data} onRecord={(faults) => { setComparison(null); void record(data.instrument, faults, 'incident'); }} />
        <Field label="Or open a recording exported with tools/bf export (.bfa)">
          {(id) => <input id={id} type="file" accept=".bfa" onChange={(e) => { const f = e.target.files?.[0]; e.target.value = ''; if (f) { setComparison(null); void importArchive(f); } }} />}
        </Field>
        {phase === 'ready' && failure && <Failed failure={failure} what="The file was not opened" />}
      </section>
      <section aria-label="Replay">
        <Segments label="Partition shown in the lanes" value={partition} options={[{ value: '0', label: 'Partition P' }, { value: '1', label: 'Partition Q' }]} onChange={setPartition} />
        <Stage preset={DEMO} args={data.instrument} partition={Number(partition)}>
          {(v) => (
            <>
              <Choice label="Pause rule" value={policy} options={POLICIES} onChange={setPolicy} />
              <Strategies view={v} policy={policy} selected={selected} onSelect={setSelected} />
              <div className="actions">
                <button disabled={comparing} onClick={() => void compare()}>{comparing ? 'Comparing…' : `Compare book ${PARTITIONS[Number(partition)]} with an undisturbed run`}</button>
              </div>
              <div aria-live="polite">
                {comparison && <Notice tone={comparison.verdict === 'different' ? 'bad' : undefined} title={comparison.verdict === 'identical' ? `Identical after message ${whole(comparison.message)}` : comparison.verdict === 'different' ? `Different after message ${whole(comparison.message)}` : 'Not compared'}>{comparison.detail}</Notice>}
              </div>
            </>
          )}
        </Stage>
      </section>
      <Incidents />
      <PauseCost />
      <Inspector>{view && <StrategyDetail view={view} policy={policy} name={selected} />}</Inspector>
    </>
  );
}

function Native({ data }: { data: Summary }) {
  const n = data.recovery.native;
  const scenarios = [...new Set(data.pause.table.map((r) => r.scenario))];
  const cell = (s: string, p: string) => data.pause.table.find((r) => r.scenario === s && r.policy === p);
  return (
    <>
      <section aria-labelledby="native-recovery">
        <h2 id="native-recovery">Recovery time on the test machine</h2>
        <Figures items={[
          { label: 'Gap repaired, p50', value: nanoseconds(n.gap.ns.p50), note: `${whole(n.gap.trials)} trials` },
          { label: 'Gap repaired, p99', value: nanoseconds(n.gap.ns.p99), note: `target ${nanoseconds(n.gap.target_p99_ns)}, ${n.gap.result.toLowerCase()}` },
          { label: 'Snapshot rebuilt, p50', value: nanoseconds(n.snapshot.ns.p50), note: `${whole(n.snapshot.live_orders)} live orders` },
          { label: 'Snapshot rebuilt, p99', value: nanoseconds(n.snapshot.ns.p99), note: `target ${nanoseconds(n.snapshot.target_p99_ns)}, ${n.snapshot.result.toLowerCase()}` },
        ]} />
        <Provenance source={data.recovery.source}>From handing the last missing input to the engine until the book is trusted, in process. {data.machine.cpu_model}. No network time is included.</Provenance>
      </section>
      <section aria-labelledby="pause">
        <h2 id="pause">Global against selective pauses</h2>
        <p>Total paused strategy time per run, and decisions a rule allowed although trades inside the strategy's window were missing.</p>
        <Scroll label="Comparison of pause rules">
          <table>
            <thead><tr><th scope="col">Disturbance</th>{POLICIES.map(([p, name]) => <th key={p} scope="col" className="num">{name}</th>)}</tr></thead>
            <tbody>
              {scenarios.map((s) => (
                <tr key={s}><th scope="row">{words(s.replaceAll('-', '_'))}</th>
                  {POLICIES.map(([p]) => { const c = cell(s, p); return <td key={p} className="num">{c ? <>{fixed(c.blocked_strategy_ms, 2)} ms{c.wrong_history_allows > 0 && <><br /><span className="bad">✕ {whole(c.wrong_history_allows)} wrong</span></>}</> : 'not run'}</td>; })}
                </tr>
              ))}
            </tbody>
          </table>
        </Scroll>
        <Provenance source={data.pause.source}>Simulated time, five seeds per disturbance.</Provenance>
      </section>
    </>
  );
}

export default function Recovery() {
  const summary = useData('summary');
  const mode = useStore(settings, (s) => s.mode);
  return (
    <>
      <header>
        <h1>Recovery and time travel</h1>
        <p>{mode === 'native' ? 'Recovery times and pause rules as measured by the native laboratory.' : 'Break a feed, watch the engine find out, and go back to any moment.'}</p>
      </header>
      <Ready from={summary} what="The session settings" height={800}>{(data) => (mode === 'native' ? <Native data={data} /> : <>{mode === 'live' && <Views />}<Explore data={data} /></>)}</Ready>
    </>
  );
}

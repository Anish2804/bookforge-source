import { type ReactNode, useEffect, useState } from 'react';
import { type Source, type Summary, useData } from '../lib/data';
import { date, fixed, nanoseconds, whole, words } from '../lib/format';
import { compareWithClean, go, recording, record } from '../lib/recording';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Facts, Inspector, Notice, Ready, Scroll, Verdict } from '../ui/kit';
import { Pipeline } from '../ui/pipeline';
import { DEMO, LINE_B, Stage, Strategies, StrategyDetail } from '../ui/stage';

/** Records the demonstration once per visit; a recording the reader made elsewhere stays. */
export function useDemonstration(args: string): void {
  const empty = useStore(recording, (r) => r.phase === 'empty');
  useEffect(() => {
    if (empty) void record(args, DEMO.faults, 'incident');
  }, [args, empty]);
}

function Replay({ data }: { data: Summary }) {
  useDemonstration(data.instrument);
  const [selected, setSelected] = useState('alfa_executions');
  const view = useStore(recording, (r) => r.view);
  return (
    <>
      <Stage preset={DEMO} args={data.instrument} compact>
        {(v) => <Strategies view={v} policy="dependent_history" selected={selected} onSelect={setSelected} />}
      </Stage>
      <Inspector>{view && <StrategyDetail view={view} policy="dependent_history" name={selected} />}</Inspector>
    </>
  );
}

/** One row per question. Missed targets stand beside the met ones. */
function Findings({ data }: { data: Summary }) {
  const regimes = Object.values(data.holdout.regimes);
  const seen = regimes.filter((r) => r.seen);
  const faster = seen.filter((r) => r.objectives.throughput.ratio.ci95[1] < 1).map((r) => r.objectives.throughput.ratio.ratio);
  const { regime, throughput } = data.holdout.findings.predeclared_regime;
  const wanted = 1 - data.holdout.protocol.targets.improvement_percent_in_predeclared_regime / 100;
  const verdicts = Object.values(data.generalization.targets).flatMap((t) => Object.values(t));
  const met = verdicts.filter((v) => v === 'MET').length;
  const rows: { asked: string; found: ReactNode; of: string; source: Source }[] = [
    { asked: 'Is a searched layout faster than the best hand-written book?', found: <>Yes, in {faster.length} of {seen.length} known workloads. Updates took {fixed(Math.min(...faster), 2)} to {fixed(Math.max(...faster), 2)} of its time. The target was at most {fixed(wanted, 2)} for the {words(regime)} workload.</>, of: throughput.ci95[1] <= wanted ? 'MET' : 'MISSED', source: data.holdout.source },
    { asked: 'Can the choice be made for unfamiliar workloads?', found: <>For the mean time, yes. For p99 it is not reliable: {met} of {verdicts.length} targets were met. <a href="#/evidence?mode=native">See each interval</a></>, of: met === verdicts.length ? 'MET' : 'MISSED', source: data.generalization.source },
    { asked: 'Is the published view on time at half load?', found: <>{nanoseconds(data.tail.subjects.engine.p50)} in the median, but {nanoseconds(data.tail.subjects.engine['p99.9'])} at p99.9 against a limit of {nanoseconds(data.tail.limit_ns['p99.9'])}.</>, of: data.tail.verdict, source: data.tail.source },
    { asked: 'Did a strategy ever act on an incomplete book?', found: <>No. An independent judge checked {whole(data.recovery.evaluations)} decisions in {data.recovery.runs} disturbed runs and found {data.recovery.unsafe_allows} unsafe.</>, of: data.recovery.unsafe_allows === 0 ? 'MET' : 'MISSED', source: data.recovery.source },
    { asked: 'Does recording every input hold the engine up?', found: <>In the last run for {nanoseconds(data.io.journal.append_max_ns.ring)} at most, against {nanoseconds(data.io.journal.append_max_ns.direct)} without a thread for the disk. The limit is 1 ms. A drive that falls behind holds the engine up for tens of milliseconds.</>, of: data.drive_verdict, source: data.io.source },
    { asked: 'Can the drive keep up with a million messages a second?', found: <>Not at all times. In the slowest repetition of the last run it took in {fixed(data.engine.journal.worst_ratio, 2)} times that. The target was 1.25. An earlier run on a tired drive gave 0.48.</>, of: data.drive_verdict, source: data.engine.source },
  ];
  return (
    <section aria-labelledby="findings">
      <h2 id="findings">What the measurements say</h2>
      <Scroll label="Results">
        <table className="results">
          <thead><tr><th scope="col">Question</th><th scope="col">Result</th><th scope="col">Target</th><th scope="col">Evidence</th></tr></thead>
          <tbody>{rows.map((r) => <tr key={r.asked}><th scope="row">{r.asked}</th><td>{r.found}</td><td><Verdict of={r.of} /></td><td className="fine muted"><code>{r.source.file.replace('evidence/', '')}</code><br />{date(r.source.recorded_utc)}</td></tr>)}</tbody>
        </table>
      </Scroll>
      <p className="source">One laptop: {data.machine.cpu_model}. Synthetic sessions, and no real network. Every target was set before its run.</p>
    </section>
  );
}

function Tour({ data }: { data: Summary }) {
  const [result, setResult] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);
  const step = async (position: 'incident' | 'recovered' | 'start'): Promise<void> => {
    if (recording.get().faults.join() !== DEMO.faults.join()) await record(data.instrument, DEMO.faults, 'incident');
    const { transitions } = recording.get();
    const incident = transitions.find((t) => t.cause === 'gap');
    const recovered = transitions.find((t) => t.cause === 'snapshot_applied');
    if (position === 'incident' && incident) await go(incident.position);
    if (position === 'recovered' && recovered) await go(recovered.position);
    document.getElementById('replay')?.scrollIntoView({ block: 'start' });
  };
  const compare = async (): Promise<void> => {
    setBusy(true);
    await step('recovered');
    const c = await compareWithClean(0);
    setResult(`${c.verdict === 'identical' ? 'Identical' : c.verdict === 'different' ? 'Different' : 'Not compared'} after message ${whole(c.message)}. ${c.detail}`);
    setBusy(false);
  };
  return (
    <section aria-labelledby="tour">
      <h2 id="tour">Two-minute tour</h2>
      <ol className="tour">
        <li><p>Lose message 101 on both lines.</p><button onClick={() => void step('incident')}>Go to the loss</button></li>
        <li><p>A snapshot arrives and the book is trusted again. The rolling strategy stays paused, because a snapshot holds no trades.</p><button onClick={() => void step('recovered')}>Go to the recovery</button></li>
        <li><p>Check the rebuilt book against an undisturbed run.</p><button disabled={busy} onClick={() => void compare()}>{busy ? 'Comparing…' : 'Compare the books'}</button></li>
        <li><p>Lose it on line A only. Line B repairs the gap without a request.</p><button onClick={() => void record(data.instrument, LINE_B.faults, 'incident').then(() => document.getElementById('replay')?.scrollIntoView({ block: 'start' }))}>Record that session</button></li>
        <li><p>Apply one event and see which bytes of the book it changes.</p><button onClick={() => choose({ screen: 'memory' })}>Open the inspector</button></li>
      </ol>
      <p className="small" aria-live="polite">{result}</p>
    </section>
  );
}

export default function Overview() {
  const summary = useData('summary');
  const mode = useStore(settings, (s) => s.mode);
  return (
    <>
      <header>
        <h1 className="claim">An order book is only useful while it is right.</h1>
        <p className="lead">BookForge is a C++ engine that rebuilds an exchange's order book from a feed that loses messages, and a search for the memory layout that updates it fastest.</p>
      </header>
      <Ready from={summary} what="The summary of results" height={900}>
        {(data) => {
          const findings = <Findings key="findings" data={data} />;
          const replay = (
            <section key="replay" id="replay" aria-labelledby="replay-title">
              <h2 id="replay-title">Watch a feed lose message 101</h2>
              <p>{DEMO.story}</p>
              <Replay data={data} />
            </section>
          );
          const tour = <Tour key="tour" data={data} />;
          return (
            <>
              <div className="three">
                <div><h2>The problem</h2><p>An exchange sends only changes. Lose one, and every price after it may be wrong while the book still looks fine.</p></div>
                <div><h2>Why it matters</h2><p>A strategy that trusts such a book trades against orders that are gone. A book that is right but late is no better.</p></div>
                <div><h2>What this does</h2><p>It knows at every message whether its book is complete, stops the strategies that depend on a gap, and repairs it. Its speed is measured, misses included.</p></div>
              </div>
              {mode === 'native' ? [findings, replay, tour] : [replay, tour, findings]}
              <section aria-labelledby="parts"><h2 id="parts">How it is built</h2><Pipeline data={data} /></section>
              <section aria-labelledby="status">
                <h2 id="status">Status and access</h2>
                <Notice title="The source repository is private">There is no public download yet. Every number here names the command and the evidence file that produced it. This page itself is free software: <a href="licenses.txt">licences</a>.</Notice>
                <Facts rows={[
                  ['Requirements', `${data.requirements.filter((r) => r.status === 'VERIFIED').length} of ${data.requirements.length} verified`],
                  ['Data', 'synthetic; no market data is included'],
                  ['Last native campaign', date(data.baseline.source.recorded_utc)],
                ]} />
                <div className="actions"><button onClick={() => choose({ screen: 'system', mode: 'native' })}>See limits and open work</button></div>
              </section>
            </>
          );
        }}
      </Ready>
    </>
  );
}

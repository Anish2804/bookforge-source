import { useEffect, useState } from 'react';
import { type Summary, useData } from '../lib/data';
import { date, fixed, nanoseconds, ratio, share, whole } from '../lib/format';
import { compareWithClean, go, recording, record } from '../lib/recording';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Facts, Figures, Inspector, Notice, Provenance, Ready } from '../ui/kit';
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

function Findings({ data }: { data: Summary }) {
  const seen = Object.entries(data.holdout.regimes).filter(([, r]) => r.seen);
  const faster = seen.filter(([, r]) => r.objectives.throughput.ratio.ci95[1] < 1);
  const unseen = Object.entries(data.holdout.regimes).filter(([, r]) => !r.seen);
  const lost = unseen.filter(([, r]) => r.objectives.throughput.ratio.ci95[0] > 1);
  const best = Math.min(...faster.map(([, r]) => r.objectives.throughput.ratio.ratio));
  const worst = Math.max(...faster.map(([, r]) => r.objectives.throughput.ratio.ratio));
  const b2 = data.baseline.stats.B2!;
  return (
    <section aria-labelledby="findings">
      <h2 id="findings">What the measurements say</h2>
      <ul className="rows">
        <li><strong>A layout chosen for a known workload beat the best hand-written book in {faster.length} of {seen.length} cases.</strong> On sessions it had not seen, updates took {fixed(best, 2)} to {fixed(worst, 2)} of the baseline's time.</li>
        <li><strong>The choice did not carry over to new kinds of workload.</strong> The fallback was slower than the baseline in {lost.length} of {unseen.length} such cases and never faster. <a href="#/evidence?mode=native">See each interval</a>.</li>
        <li><strong>No decision used an incomplete input.</strong> {whole(data.recovery.evaluations)} decisions in {data.recovery.runs} disturbed recovery runs were checked by an independent judge: {data.recovery.unsafe_allows} were unsafe.</li>
      </ul>
      <Figures items={[
        { label: 'Hand-written baseline, median update', value: nanoseconds(b2.latency_ns.p50), note: `p99 ${nanoseconds(b2.latency_ns.p99)}, timer included` },
        { label: 'Repair of a gap, p99', value: nanoseconds(data.recovery.native.gap.ns.p99), note: `${whole(data.recovery.native.gap.live_orders)} live orders, in process` },
        { label: 'Decisions checked', value: whole(data.recovery.evaluations), note: `${share(data.recovery.allowed / data.recovery.evaluations)} allowed, ${data.recovery.unsafe_allows} unsafe` },
      ]} />
      <Provenance source={data.holdout.source}>Frozen selection {data.holdout.selection}, evaluated once. One laptop: {data.machine.cpu_model}. Synthetic sessions; decoded updates without networking.</Provenance>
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
      <ol className="rows">
        <li>Step an add and a cancel, and see which bytes they change. <a href="#/memory">Open the memory inspector</a></li>
        <li>Lose message 101 on both lines. <button onClick={() => void step('incident')}>Go to the loss</button></li>
        <li>The snapshot arrives and the book is trusted again. The rolling strategy stays paused, because a snapshot holds no trades. <button onClick={() => void step('recovered')}>Go to the recovery</button></li>
        <li>Check the rebuilt book against an undisturbed run. <button disabled={busy} onClick={() => void compare()}>{busy ? 'Comparing…' : 'Compare the books'}</button><p className="small" aria-live="polite">{result}</p></li>
        <li>Lose it on line A only: line B repairs the gap without a request. <button onClick={() => void record(data.instrument, LINE_B.faults, 'incident').then(() => document.getElementById('replay')?.scrollIntoView({ block: 'start' }))}>Record that session</button></li>
      </ol>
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
        <p className="lead">BookForge measures how the memory layout of an order book changes its speed, and rebuilds market-data feeds that lose messages. It reports what it cannot know instead of guessing.</p>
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
          return (
            <>
              {mode === 'native' ? [findings, replay] : [replay, findings]}
              <Tour data={data} />
              <section aria-labelledby="parts">
                <h2 id="parts">How it is built</h2>
                <ol className="rows">
                  <li><strong>Feed.</strong> Two lines carry the same numbered messages. The merger takes whichever copy arrives first and notices a missing number.</li>
                  <li><strong>Recovery.</strong> Each partition states whether its book is complete. Repair goes from the other line, to a retransmission, to a snapshot.</li>
                  <li><strong>Book.</strong> One contract, 108 generated layouts, two hand-written ones and a readable reference that all of them must match.</li>
                  <li><strong>Readiness.</strong> A strategy acts only when the inputs it uses are complete, current and trading.</li>
                  <li><strong>Journal.</strong> Every input is recorded, so any moment can be rebuilt and inspected.</li>
                </ol>
              </section>
              <section aria-labelledby="status">
                <h2 id="status">Status and access</h2>
                <Notice title="The source repository is private">There is no public download yet. Every number here names the command and the evidence file that produced it. This page itself is free software: <a href="licenses.txt">licences</a>.</Notice>
                <Facts rows={[
                  ['Requirements', `${data.requirements.filter((r) => r.status === 'VERIFIED').length} of ${data.requirements.length} verified`],
                  ['Data', 'synthetic; no market data is included'],
                  ['Last native campaign', date(data.baseline.source.recorded_utc)],
                  ['Balanced workload, held-out sessions', `${ratio(data.holdout.regimes.balanced!.objectives.throughput.ratio)} of the baseline's time`],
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

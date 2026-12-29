import { type FormEvent, useCallback, useEffect, useRef, useState } from 'react';
import type { Summary } from '../lib/data';
import { useLoaded } from '../lib/data';
import { type Failure, failureOf } from '../lib/engine';
import { fixed, whole, words } from '../lib/format';
import { type Dataset, type Frame, type Job, cancelJob, datasets, detect, followJob, job as readJob, jobs, live, recoveryRuns, repeatJob, runMetrics, signIn, startJob } from '../lib/live';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { type Draw, Drawing } from './canvas';
import { Choice, Facts, Failed, Field, Meter, Notice, Ready, Scroll } from './kit';
import { StateMark, causeText } from './stage';

export function Connection() {
  const { phase, failure, capabilities } = useStore(live, (l) => l);
  const [token, setToken] = useState('');
  const [refused, setRefused] = useState<Failure | null>(null);
  const [busy, setBusy] = useState(false);
  const submit = async (e: FormEvent): Promise<void> => {
    e.preventDefault();
    setBusy(true);
    setRefused(null);
    try {
      await signIn(token.trim());
      choose({ mode: 'live' });
    } catch (x) {
      setRefused(failureOf(x));
    }
    setToken('');
    setBusy(false);
  };
  if (phase === 'unknown') return <p className="muted small">Looking for a local service…</p>;
  if (phase === 'absent') {
    return <Notice title="No live engine on this site" actions={<button onClick={() => void detect()}>Look again</button>}>Reason: this page was not served by a local BookForge service. Start one with <code>tools/bf service run</code> and open the address it prints. Everything else on this page works without it.</Notice>;
  }
  if (phase === 'lost') {
    return <Notice tone="warn" alert title="The live engine stopped answering" actions={<button onClick={() => void detect()}>Reconnect</button>}>Reason: {failure?.message ?? 'the connection was lost'}. Finished runs are kept on the machine and will be listed again.</Notice>;
  }
  if (phase === 'signed_out') {
    return (
      <form onSubmit={(e) => void submit(e)}>
        <h3>Connect to the live engine</h3>
        <p className="small">The service on this machine wrote a session token to a private file and printed the file's name when it started.</p>
        <div className="filters">
          <Field label="Session token">{(id) => <input id={id} type="password" autoComplete="off" spellCheck={false} value={token} onChange={(e) => setToken(e.target.value)} />}</Field>
          <button className="primary" type="submit" disabled={busy || token.trim() === ''}>{busy ? 'Connecting…' : 'Connect'}</button>
        </div>
        {refused && <p className="small bad" role="alert">Not connected. Reason: {refused.message}. Copy the token from the newest session file; it changes when the service restarts.</p>}
      </form>
    );
  }
  return (
    <>
      <p className="small"><strong className="good">● Connected</strong> to the local service, version {capabilities!.version}.</p>
      <Facts rows={[['Layout measurements', capabilities!.job_modes.screen ? 'available' : capabilities!.measurement.mains_power ? 'unavailable: the layout programs are not built' : 'unavailable: the machine runs on battery, so timings would not be comparable'],
        ['Recovery runs', capabilities!.job_modes.recovery ? 'available' : 'unavailable: the native tools are not built'], ['Held-out data', 'can be read, never run']]} />
    </>
  );
}

const STATES: Record<Job['state'], string> = { queued: '○ waiting', running: '◐ running', succeeded: '● finished', failed: '✕ failed', cancelled: '‖ stopped' };

function Row({ initial, onRepeat }: { initial: Job; onRepeat: (j: Job) => Promise<void> }) {
  const [j, setJob] = useState(initial);
  const [open, setOpen] = useState(false);
  const [failure, setFailure] = useState<Failure | null>(null);
  const active = j.state === 'queued' || j.state === 'running';
  useEffect(() => (active ? followJob(initial.id, () => void readJob(initial.id).then(setJob, () => undefined)) : undefined), [initial.id, active]);
  const act = async (f: () => Promise<unknown>): Promise<void> => { setFailure(null); await f().catch((e: unknown) => setFailure(failureOf(e))); };
  const what = j.request.mode === 'screen' ? `${j.request.candidate_ids!.join(', ')} on ${j.request.dataset_id}` : `${words(j.request.scenario!.replaceAll('-', '_'))} on ${j.request.dataset_id}`;
  return (
    <li>
      <div className="actions"><strong>{STATES[j.state]}</strong><span className="small">{what}</span><span className="small muted">{whole(j.done)} of {whole(j.total)}{j.estimate_s !== null && `, about ${fixed(j.estimate_s, 0)} s left`}</span></div>
      {active && <Meter value={j.done / Math.max(1, j.total)} label="Progress of the job" />}
      {j.error_code && <p className="small bad">Reason: {words(j.error_code)}. Run it again; if it fails again, the log of the service has the details.</p>}
      <div className="actions">
        {active && <button disabled={j.cancel_requested} onClick={() => void act(() => cancelJob(j.id).then(setJob))}>{j.cancel_requested ? 'Stopping…' : 'Stop'}</button>}
        {(j.state === 'cancelled' || j.state === 'failed') && <button onClick={() => void act(() => onRepeat(j))}>Run again</button>}
        {j.run_ids.length > 0 && <button aria-expanded={open} onClick={() => setOpen(!open)}>{open ? 'Hide results' : `Results of ${j.run_ids.length} runs`}</button>}
      </div>
      {failure && <Failed failure={failure} what="The service refused" />}
      {open && <Results ids={j.run_ids} />}
    </li>
  );
}

function Results({ ids }: { ids: string[] }) {
  const loaded = useLoaded(() => Promise.all(ids.slice(0, 12).map(runMetrics)), ids.join());
  return (
    <Ready from={loaded} what="The metrics" height={120}>
      {(all) => {
        const names = all[0]?.items.slice(0, 8) ?? [];
        return (
          <Scroll label="Metrics of the runs">
            <table>
              <thead><tr><th scope="col">Run</th>{names.map((m) => <th key={m.name} scope="col" className="num">{words(m.name)}, {m.unit}</th>)}</tr></thead>
              <tbody>{all.map((r, i) => <tr key={ids[i]}><th scope="row">{i + 1}</th>{names.map((m) => { const x = r.items.find((y) => y.name === m.name); return <td key={m.name} className="num">{x?.value == null ? <span className="muted" title={x?.missing_reason ?? ''}>unavailable</span> : fixed(x.value, x.value < 100 ? 2 : 0)}</td>; })}</tr>)}</tbody>
            </table>
          </Scroll>
        );
      }}
    </Ready>
  );
}

const key = (): string => crypto.randomUUID();
export function Jobs({ mode }: { mode: 'screen' | 'recovery' }) {
  const phase = useStore(live, (l) => l.phase);
  const capabilities = useStore(live, (l) => l.capabilities);
  const layout = useStore(settings, (s) => s.layout);
  const [version, setVersion] = useState(0);
  const listed = useLoaded(jobs, `${phase}/${version}`);
  const data = useLoaded(() => datasets(mode === 'screen' ? 'events' : 'recovery'), `${phase}/${mode}`);
  const [dataset, setDataset] = useState('');
  const [scenario, setScenario] = useState('');
  const [failure, setFailure] = useState<Failure | null>(null);
  const [busy, setBusy] = useState(false);
  if (phase !== 'connected') return <Connection />;
  const chosen = dataset || data.data?.[0]?.id || '';
  const allowed = capabilities!.job_modes[mode];
  const add = async (run: () => Promise<Job>): Promise<void> => {
    setBusy(true);
    setFailure(null);
    try {
      await run();
      setVersion((n) => n + 1);
    } catch (e) {
      setFailure(failureOf(e));
    }
    setBusy(false);
  };
  const name = (d: Dataset): string => `${d.id}, ${d.split}, ${whole(d.row_count)} rows`;
  return (
    <section aria-labelledby="jobs">
      <h2 id="jobs">{mode === 'screen' ? 'Measure on this machine' : 'Run a recovery on this machine'}</h2>
      <Ready from={data} what="The datasets" height={80}>
        {(d) => (d.length === 0 ? <Notice title="No dataset to run">Reason: the catalog holds none of this kind. Generate one with <code>tools/bf forge train</code>, then restart the service.</Notice> : (
          <div className="filters">
            <Choice label="Dataset" value={chosen} options={d.map((x) => [x.id, name(x)] as const)} onChange={setDataset} />
            {mode === 'recovery' && <Choice label="Disturbance" value={scenario || capabilities!.scenarios[0]!} options={capabilities!.scenarios.map((s) => [s, words(s.replaceAll('-', '_'))] as const)} onChange={setScenario} />}
            <button className="primary" disabled={busy || !allowed} onClick={() => void add(() => startJob(mode === 'screen' ? { mode, candidate_ids: [layout], dataset_id: chosen, seed: 1, repetitions: 10 } : { mode, dataset_id: chosen, scenario: scenario || capabilities!.scenarios[0]! }, key()))}>
              {mode === 'screen' ? `Measure ${layout}, 10 runs` : 'Start'}
            </button>
          </div>
        ))}
      </Ready>
      {!allowed && <Notice title="Not available now">Reason: {mode === 'screen' && !capabilities!.measurement.mains_power ? 'the machine runs on battery, and timings taken then cannot be compared. Plug it in and look again.' : 'the native programs are not built. Build them with tools/bf build --preset release.'}</Notice>}
      {failure && <Failed failure={failure} what="The job was not started" />}
      <Ready from={listed} what="The jobs" height={120}>{(l) => (l.items.length === 0 ? <p className="muted small">No job yet.</p> : <ul className="rows">{l.items.filter((j) => j.request.mode === mode).map((j) => <Row key={`${j.id}/${j.state}`} initial={j} onRepeat={(x) => add(() => repeatJob(x, key()))} />)}</ul>)}</Ready>
    </section>
  );
}

/** A native recovery run, streamed. Frames are complete views, so a lost one costs smoothness only. */
export function Views() {
  const phase = useStore(live, (l) => l.phase);
  const runs = useLoaded(recoveryRuns, phase);
  const [run, setRun] = useState('');
  const [frame, setFrame] = useState<Frame | null>(null);
  const [age, setAge] = useState(0);
  const [status, setStatus] = useState<'closed' | 'open' | 'lost'>('closed');
  const socket = useRef<WebSocket | null>(null);
  const last = useRef({ position: 0, heard: 0 });
  const chosen = run || runs.data?.items[0]?.id || '';
  const connect = useCallback((id: string, refresh: number) => {
    socket.current?.close();
    const url = new URL(`api/v1/runs/${id}/views?refresh=${refresh}`, document.baseURI);
    url.protocol = url.protocol === 'https:' ? 'wss:' : 'ws:';
    const s = new WebSocket(url);
    socket.current = s;
    s.onopen = () => setStatus('open');
    s.onmessage = ({ data }) => {
      const f = JSON.parse(data as string) as Frame;
      if (f.schema !== 'bf.view.v1') return s.close();
      last.current = { position: f.refresh, heard: performance.now() };
      setFrame(f);
    };
    s.onclose = () => { if (socket.current === s) setStatus('lost'); };
  }, []);
  useEffect(() => () => { const s = socket.current; socket.current = null; s?.close(); }, []);
  useEffect(() => {
    const timer = setInterval(() => setAge(last.current.heard ? performance.now() - last.current.heard : 0), 500);
    return () => clearInterval(timer);
  }, []);
  if (phase !== 'connected') return <Connection />;
  const send = (command: object): void => socket.current?.send(JSON.stringify(command));
  return (
    <section aria-labelledby="views">
      <h2 id="views">Native recovery runs</h2>
      <Jobs mode="recovery" />
      <Ready from={runs} what="The recovery runs" height={80}>
        {(r) => (r.items.length === 0 ? <Notice title="No recorded recovery run" actions={<button onClick={runs.retry}>Look again</button>}>Reason: none has finished yet. Start one above.</Notice> : (
          <div className="filters">
            <Choice label="Run" value={chosen} options={r.items.map((x) => [x.id, `${x.parameters.scenario ?? 'recovery'}, seed ${x.seed}`] as const)} onChange={(v) => { setRun(v); setFrame(null); setStatus('closed'); const s = socket.current; socket.current = null; s?.close(); }} />
            {status !== 'open' && <button className="primary" onClick={() => connect(chosen, status === 'lost' ? last.current.position : 0)}>{status === 'lost' ? `Reconnect at input ${whole(last.current.position)}` : 'Open its live view'}</button>}
          </div>
        ))}
      </Ready>
      {status === 'lost' && <Notice tone="warn" alert title="The view stopped">Reason: the connection ended or its time limit was reached. The last view stays below and is {fixed(age / 1000, 0)} s old.</Notice>}
      {frame && (
        <div className="stage">
          <p className="fine muted">Native recording, input {whole(frame.view.position)} of {whole(frame.inputs)}. {whole(frame.dropped)} views skipped because newer ones replaced them.</p>
          <div className="feeds">{frame.view.partitions.map((p, i) => <div className="feed" key={i}><span className="small muted">Partition {i === 0 ? 'P' : 'Q'}</span><StateMark state={p.state} /><span>{causeText(p.cause)}</span><span className="muted">Next message {whole(p.next)}</span></div>)}</div>
          <div className="actions">
            <button className="primary" disabled={status !== 'open'} onClick={() => send({ type: 'play', percent: 1 })}>Play at 1%</button>
            <button disabled={status !== 'open'} onClick={() => send({ type: 'pause' })}>Pause</button>
            <button disabled={status !== 'open'} onClick={() => send({ type: 'step', count: -1 })}>−1<span className="hidden"> input</span></button>
            <button disabled={status !== 'open'} onClick={() => send({ type: 'step', count: 1 })}>+1<span className="hidden"> input</span></button>
            <button disabled={status !== 'open'} onClick={() => send({ type: 'seek', position: 0 })}>Rewind</button>
          </div>
        </div>
      )}
    </section>
  );
}

interface Watched { schema: string; engine: number; sequence: number; sent_ms: number; next: number; state: string; bid: [number, number] | null; ask: [number, number] | null; offered: number; dropped: number; refused: number; ended: boolean }
const KEPT = 240; // views in the picture, twelve seconds at full speed

/** An engine that runs now, as its observer samples it. Nothing here can slow the engine by waiting. */
export function Watch() {
  const phase = useStore(live, (l) => l.phase);
  const [views, setViews] = useState<readonly Watched[]>([]);
  const [status, setStatus] = useState<'closed' | 'open' | 'lost'>('closed');
  const [age, setAge] = useState(0);
  const socket = useRef<WebSocket | null>(null);
  const stop = useCallback(() => { const s = socket.current; socket.current = null; s?.close(); setStatus('closed'); }, []);
  const watch = (): void => {
    stop();
    const url = new URL('api/v1/live', document.baseURI);
    url.protocol = url.protocol === 'https:' ? 'wss:' : 'ws:';
    const s = new WebSocket(url);
    socket.current = s;
    s.onopen = () => setStatus('open');
    s.onmessage = ({ data }) => {
      const v = JSON.parse(data as string) as Watched;
      if (v.schema !== 'bf.live.v1') return s.close();
      setAge(Date.now() - v.sent_ms);
      setViews((old) => [...(old.at(-1)?.engine === v.engine ? old.slice(1 - KEPT) : []), v]);
    };
    s.onclose = () => { if (socket.current === s) setStatus('lost'); };
  };
  useEffect(() => () => { const s = socket.current; socket.current = null; s?.close(); }, []);
  const v = views.at(-1);
  useEffect(() => {
    if (!v || status !== 'open') return;
    const timer = setInterval(() => setAge(Date.now() - v.sent_ms), 500);
    return () => clearInterval(timer);
  }, [v, status]);
  const draw = useCallback<Draw>((g, width, height, ink) => {
    const prices = views.flatMap((x) => [x.bid, x.ask]).flatMap((l) => (l ? [l[0]] : []));
    if (prices.length === 0) return;
    const low = Math.min(...prices);
    const span = Math.max(1, Math.max(...prices) - low);
    const x = (i: number): number => (i / (KEPT - 1)) * width;
    const y = (p: number): number => height - 12 - ((p - low) / span) * (height - 24);
    for (const [side, colour, dash] of [['bid', 's1', []], ['ask', 's2', [6, 4]]] as const) {
      g.strokeStyle = ink(colour);
      g.lineWidth = 2;
      g.setLineDash([...dash]);
      g.beginPath();
      let pen = false;
      views.forEach((w, i) => {
        const level = w[side];
        if (!level) { pen = false; return; }
        if (pen) g.lineTo(x(i), y(level[0])); else g.moveTo(x(i), y(level[0]));
        pen = true;
      });
      g.stroke();
    }
    g.setLineDash([]);
  }, [views]);
  if (phase !== 'connected') return null;
  const quiet = v !== undefined && !v.ended && age > 1000;
  return (
    <div role="region" aria-label="Running engine">
      <div className="actions">
        {status === 'open' ? <button onClick={stop}>Stop watching</button> : <button className="primary" onClick={watch}>{status === 'lost' ? 'Watch again' : 'Watch the running engine'}</button>}
      </div>
      {status === 'lost' && <Notice tone="warn" alert title="The live view stopped">Reason: the connection ended or its time limit was reached. {v ? 'The last view stays below.' : 'No view had arrived.'}</Notice>}
      {status === 'open' && !v && <Notice title="Waiting for an engine">Reason: none has reported since the service started. Start one with <code>tools/bf service watch</code>.</Notice>}
      {v && (
        <>
          <p className="small"><strong>{v.ended ? '■ Ended' : quiet ? '◐ No recent view' : status === 'open' ? '● Running' : '‖ Not watched'}</strong>. Synthetic messages. The newest view was taken from the engine {fixed(Math.max(0, age) / 1000, 1)} s ago.</p>
          <Drawing draw={draw} height={120} label={`Best bid and best ask in the last ${views.length} views`} />
          <p className="fine muted">Solid: best bid. Dashed: best ask. Prices in ticks, oldest view left.</p>
          <Facts rows={[['State', words(v.state)], ['Next message', <output key="n" id="live-next">{whole(v.next)}</output>], ['Best bid', v.bid ? `${whole(v.bid[0])}, quantity ${whole(v.bid[1])}` : 'none'], ['Best ask', v.ask ? `${whole(v.ask[0])}, quantity ${whole(v.ask[1])}` : 'none'],
            ['Samples taken', whole(v.offered - v.dropped)], ['Samples dropped', `${whole(v.dropped)}, so that the engine never waits`], ['Views not delivered', whole(v.refused)]]} />
        </>
      )}
    </div>
  );
}

export function LiveNote({ data }: { data: Summary }) {
  return <p className="source">Numbers from this service come from the machine that serves the page and are not part of the published evidence, which was recorded on a {data.machine.cpu_model}.</p>;
}

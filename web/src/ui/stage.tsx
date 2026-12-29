import { useCallback, useEffect, useMemo, useState } from 'react';
import { engineState, failureOf } from '../lib/engine';
import { fixed, nanoseconds, whole, words } from '../lib/format';
import { type FeedState, type Input, type Policy, type StrategyDecision, type Transition, type View, go, inputs, nextChange, pause, play, record, recording, step } from '../lib/recording';
import { useStore } from '../lib/store';
import { type Draw, Drawing, type Ink, hatch } from './canvas';
import { Announce, Choice, Failed, useWidth } from './kit';

export const PARTITIONS = ['P', 'Q'];
interface Preset {
  name: string;
  faults: string[];
  story: string;
}
/** Message 101 is lost on both lines and the repair server never answers, so only a snapshot helps. */
export const DEMO: Preset = {
  name: 'Message 101 lost on both lines',
  faults: ['lose:0:ab:101:1', 'dropreq:0:9'],
  story: 'Both lines lose the packet that carries message 101 of partition P, and no retransmission is answered. The engine stops trusting its book, asks three times, then rebuilds from a snapshot.',
};
export const LINE_B: Preset = {
  name: 'Message 101 lost on line A only',
  faults: ['lose:0:a:101:1'],
  story: 'Line A loses the packet that carries message 101. Line B delivers its copy a moment later, so no request is sent.',
};

const MARKS: Record<FeedState, { ink: Parameters<Ink>[0]; pattern: 'solid' | 'hatch' | 'empty'; says: string }> = {
  COLD: { ink: 'muted', pattern: 'empty', says: 'nothing received yet' },
  WARMING: { ink: 'muted', pattern: 'hatch', says: 'session known, completeness not' },
  READY: { ink: 'good', pattern: 'solid', says: 'every message known to exist is applied' },
  SUSPECT: { ink: 'warn', pattern: 'hatch', says: 'something is missing; waiting for the other line' },
  REPAIRING: { ink: 'warn', pattern: 'solid', says: 'retransmission requested' },
  REBUILDING: { ink: 'bad', pattern: 'hatch', says: 'snapshot requested' },
  FAILED: { ink: 'bad', pattern: 'solid', says: 'automatic recovery gave up' },
  STOPPED: { ink: 'muted', pattern: 'solid', says: 'the session ended completely' },
};
const REASONS: Record<string, string> = {
  none: 'may act', partition_not_ready: 'its own feed is not ready', other_partition_not_ready: 'another feed is not ready', not_trading: 'the instrument is not trading yet',
  history_incomplete: 'trades inside its window were never seen', input_stale: 'its feed has been silent too long', clock_skew: 'its two feeds are too far apart in time',
};
const CAUSES: Record<string, string> = {
  first_frame: 'first packet of the session', complete: 'nothing is missing any more', gap: 'a message is missing', retransmit_timeout: 'no answer to the retransmission request', snapshot_applied: 'snapshot applied, later messages replayed',
  session_ended: 'end of session', silence: 'the feed fell silent', book_rejected: 'a message contradicted the book', conflicting_copies: 'the two lines disagree', window_exceeded: 'more is missing than the repair window holds',
  unknown_session: 'packets of an unknown session', session_started: 'a new session started', snapshot_timeout: 'no usable snapshot arrived',
};
export const reason = (code: string): string => REASONS[code] ?? words(code);
export const causeText = (code: string): string => CAUSES[code] ?? words(code);

export function StateMark({ state }: { state: FeedState }) {
  const m = MARKS[state];
  const colour = `var(--${m.ink})`;
  return (
    <span className="state">
      <svg width="14" height="14" viewBox="0 0 14 14" aria-hidden="true">
        <rect x="1" y="1" width="12" height="12" rx="2" fill={m.pattern === 'solid' ? colour : 'none'} stroke={colour} strokeWidth="2" />
        {m.pattern === 'hatch' && <path d="M2 9 9 2M5 12l7-7" stroke={colour} strokeWidth="2" />}
      </svg>
      {state}
    </span>
  );
}

// ---- Timeline ----

function segments(transitions: Transition[], partition: number, end: number): { from: number; to: number; state: FeedState }[] {
  const out: { from: number; to: number; state: FeedState }[] = [];
  let at = 0;
  let state: FeedState = 'COLD';
  for (const t of transitions) {
    if (t.partition !== partition) continue;
    if (t.position > at) out.push({ from: at, to: t.position, state });
    [at, state] = [t.position, t.to];
  }
  out.push({ from: at, to: end, state });
  return out;
}

function Timeline({ view }: { view: View }) {
  const total = useStore(recording, (r) => r.inputs);
  const transitions = useStore(recording, (r) => r.transitions);
  const draw = useCallback<Draw>((g, w, _h, ink) => {
    const left = 20;
    const x = (n: number): number => left + (n / total) * (w - left - 2);
    PARTITIONS.forEach((name, p) => {
      const y = 4 + p * 22;
      g.fillStyle = ink('muted');
      g.fillText(name, 2, y + 8);
      for (const s of segments(transitions, p, total)) {
        const m = MARKS[s.state];
        const [a, b] = [x(s.from), Math.max(x(s.to) - 1, x(s.from) + 2)];
        if (m.pattern === 'solid') {
          g.fillStyle = ink(m.ink);
          g.globalAlpha = s.state === 'READY' ? 0.55 : 1;
          g.fillRect(a, y, b - a, 16);
          g.globalAlpha = 1;
        } else {
          g.strokeStyle = ink(m.ink);
          g.strokeRect(a + 0.5, y + 0.5, b - a - 1, 15);
          if (m.pattern === 'hatch') hatch(g, a, y, b - a, 16, ink(m.ink));
        }
      }
    });
    g.fillStyle = ink('text');
    g.fillRect(x(view.position) - 1, 0, 2, 46);
  }, [total, transitions, view.position]);
  const says = PARTITIONS.map((name, p) => {
    const away = segments(transitions, p, total).filter((s, i) => i > 1 && !['READY', 'STOPPED', 'WARMING'].includes(s.state));
    return `Partition ${name} ${away.length ? `was not ready from input ${whole(away[0]!.from)} to ${whole(away.at(-1)!.to)}${away.some((s, i) => i > 0 && s.from !== away[i - 1]!.to) ? ', with breaks' : ''}` : 'stayed ready'}.`;
  }).join(' ');
  return (
    <div className="scrub">
      <Drawing draw={draw} height={48} label={`State of both partitions over ${whole(total)} inputs. ${says}`} />
      <label className="hidden" htmlFor="scrub">Position in the recording</label>
      <input id="scrub" type="range" min={0} max={total} value={view.position} aria-valuetext={`input ${whole(view.position)} of ${whole(total)}, ${fixed(view.at_ns / 1e6, 3)} milliseconds`}
        onChange={(e) => { pause(); void go(Number(e.target.value)); }} />
      <p className="fine muted">Input {whole(view.position)} of {whole(total)} · {fixed(view.at_ns / 1e6, 3)} ms after the recording started</p>
    </div>
  );
}

// ---- Packet lanes ----

const LANES = ['Line A', 'Line B', 'Repair', 'Applied'];

/** The packets that carried the messages around the cursor, as far as they had arrived. */
function usePackets(view: View, partition: number, from: number, to: number): { packets: Input[]; problem: string | null } {
  const [packets, setPackets] = useState<Input[]>([]);
  const [problem, setProblem] = useState<string | null>(null);
  const transitions = useStore(recording, (r) => r.transitions);
  const total = useStore(recording, (r) => r.inputs);
  const journal = useStore(recording, (r) => r.journal);
  // While a message is missing, the packets around it arrived long ago, when the gap opened.
  const opened = transitions.findLast((t) => t.partition === partition && t.position <= view.position && t.from === 'READY')?.position;
  const uncertain = view.gate[partition]!.gap_count > 0;
  const anchor = uncertain && opened ? opened : view.position;
  useEffect(() => {
    let current = true;
    const near = inputs(Math.max(0, anchor - 700), Math.min(total, anchor + 500));
    const recent = uncertain ? inputs(Math.max(0, view.position - 500), view.position) : Promise.resolve([]);
    Promise.all([near, recent]).then(([a, b]) => {
      if (!current) return;
      setProblem(null);
      const seen = new Map([...a, ...b].map((x) => [x.ordinal, x]));
      setPackets([...seen.values()].filter((x) => x.partition === partition && x.ordinal < view.position && x.frame === 'data' && x.first! < to && x.first! + x.count! > from));
    }, (e: unknown) => current && setProblem(failureOf(e).message));
    return () => {
      current = false;
    };
  }, [anchor, uncertain, view.position, partition, from, to, total, journal]);
  return { packets, problem };
}

function Lanes({ view, partition }: { view: View; partition: number }) {
  const [attach, width] = useWidth();
  const span = width < 480 ? 40 : width < 800 ? 72 : 112;
  const g0 = view.gate[partition]!;
  const from = Math.max(1, g0.next - Math.floor(span * 0.35));
  const to = from + span;
  const { packets, problem } = usePackets(view, partition, from, to);
  const snapshot = useStore(recording, (r) => r.transitions).findLast((t) => t.partition === partition && t.position <= view.position && t.cause === 'snapshot_applied');
  const draw = useCallback<Draw>((g, w, _h, ink) => {
    const left = 60;
    const cell = (w - left - 4) / span;
    const x = (seq: number): number => left + (seq - from) * cell;
    const row = (i: number): number => 8 + i * 34;
    LANES.forEach((name, i) => {
      g.fillStyle = ink('muted');
      g.textAlign = 'left';
      g.fillText(name, 0, row(i) + 12);
      g.fillStyle = ink('raised');
      g.fillRect(left, row(i), w - left - 4, 24);
    });
    for (const p of packets) {
      const lane = p.kind === 'retransmit' ? 2 : p.line === 0 ? 0 : 1;
      const [a, b] = [Math.max(from, p.first!), Math.min(to, p.first! + p.count!)];
      g.fillStyle = ink(lane === 0 ? 's3' : lane === 1 ? 's1' : 's2');
      g.beginPath();
      g.roundRect(x(a) + 1, row(lane) + 3, Math.max(2, (b - a) * cell - 2), 18, 3);
      g.fill();
    }
    // Applied messages end at the cursor; nothing after a gap counts as applied.
    const applied = Math.min(to, g0.next);
    g.fillStyle = ink('good');
    g.globalAlpha = 0.55;
    g.fillRect(left, row(3), Math.max(0, x(applied) - left), 24);
    g.globalAlpha = 1;
    if (snapshot && snapshot.next > from) {
      const b = Math.min(to, snapshot.next);
      hatch(g, left, row(3), x(b) - left, 24, ink('text'), 9);
    }
    if (g0.gap_count > 0 && g0.gap_first < to) {
      const b = Math.min(to, g0.gap_first + g0.gap_count);
      const wide = Math.max(4, (b - g0.gap_first) * cell);
      hatch(g, x(g0.gap_first), row(0) - 4, wide, 132, ink('bad'), 5);
      g.strokeStyle = ink('bad');
      g.lineWidth = 2;
      g.strokeRect(x(g0.gap_first), row(0) - 4, wide, 132);
      g.lineWidth = 1;
    }
    g.fillStyle = ink('muted');
    g.strokeStyle = ink('muted');
    g.textAlign = 'center';
    const every = cell * 10 > 44 ? 10 : 20;
    for (let s = from; s < to; ++s) {
      const major = s % every === 0;
      g.fillRect(x(s) + cell / 2, 146, 1, major ? 9 : 4);
      if (major) g.fillText(String(s), x(s) + cell / 2, 164);
    }
    g.fillStyle = ink('text');
    g.fillRect(x(applied) - 1, 0, 2, 152);
  }, [packets, from, to, span, g0.next, g0.gap_first, g0.gap_count, snapshot]);
  const beyond = Math.max(0, view.partitions[partition]!.missing);
  const says = g0.gap_count > 0
    ? `Partition ${PARTITIONS[partition]} waits for ${g0.gap_count === 1 ? `message ${whole(g0.gap_first)}` : `messages ${whole(g0.gap_first)} to ${whole(g0.gap_first + g0.gap_count - 1)}`}. Later messages are held back.`
    : `Partition ${PARTITIONS[partition]} has applied every message up to ${whole(g0.next - 1)}.`;
  return (
    <div ref={attach}>
      <Drawing draw={draw} height={176} label={`Packets by line above the sequence ruler, messages ${from} to ${to - 1}. ${says}`} />
      <p className="small">{says}{snapshot && g0.gap_count === 0 ? ` Messages before ${whole(snapshot.next)} came from a snapshot.` : ''}{beyond > 0 && <span className="hidden"> {beyond} missing.</span>}</p>
      {problem && <p className="small bad" role="alert">The packets cannot be shown. Reason: {problem}.</p>}
    </div>
  );
}
const LANE_KEYS = [
  { name: 'packet on line A', mark: <rect y="1" width="20" height="10" rx="2" fill="var(--s3)" /> },
  { name: 'packet on line B', mark: <rect y="1" width="20" height="10" rx="2" fill="var(--s1)" /> },
  { name: 'retransmitted', mark: <rect y="1" width="20" height="10" rx="2" fill="var(--s2)" /> },
  { name: 'missing', mark: <path d="M1 11 11 1M9 11 19 1M1 1h18v10H1z" stroke="var(--bad)" strokeWidth="1.5" fill="none" /> },
];

// ---- Feeds and strategies ----

const NEXT_ACTION: Partial<Record<FeedState, string>> = {
  SUSPECT: 'Next: wait briefly for the other line, then request a retransmission.',
  REPAIRING: 'Next: apply the retransmission, or ask again when it times out. After three attempts, request a snapshot.',
  REBUILDING: 'Next: check the snapshot, load it, then apply the messages held since.',
  FAILED: 'Next: an operator has to act.',
};

const REPAIR: readonly { state: FeedState; name: string; what: string }[] = [
  { state: 'SUSPECT', name: 'Wait', what: 'for the copy on the other line' }, { state: 'REPAIRING', name: 'Ask', what: 'for a retransmission, three times at most' },
  { state: 'REBUILDING', name: 'Rebuild', what: 'from a snapshot and the messages held since' }, { state: 'READY', name: 'Trust', what: 'the book again' },
];
/** The way back from a loss. A partition may leave it at any step for the last one. */
function RepairSteps({ state, partition }: { state: FeedState; partition: number }) {
  return <ol className="ladderlike" aria-label={`Repair of partition ${PARTITIONS[partition]}`}>{REPAIR.map((r) => <li key={r.state} data-now={r.state === state} aria-current={r.state === state ? 'step' : undefined}><strong>{r.name}</strong><span>{r.what}</span></li>)}</ol>;
}

function Feed({ view, partition, end }: { view: View; partition: number; end: number }) {
  const p = view.partitions[partition]!;
  const g = view.gate[partition]!;
  const age = view.at_ns - g.heard_ns;
  return (
    <div className="feed" role="group" aria-label={`Partition ${PARTITIONS[partition]}`}>
      <span className="small muted">Partition {PARTITIONS[partition]}</span>
      <StateMark state={p.state} />
      <span>{causeText(p.cause)}</span>
      <span className="muted">Next message {whole(p.next)}{g.gap_count > 0 && `, ${whole(p.missing || g.gap_count)} missing`}{p.state !== 'COLD' && p.state !== 'STOPPED' && view.position < end && ` · last packet ${age === 0 ? 'just now' : `${nanoseconds(age)} ago`}`}</span>
      {NEXT_ACTION[p.state] && <span>{NEXT_ACTION[p.state]}</span>}
    </div>
  );
}

export const POLICIES: readonly (readonly [Policy, string])[] = [
  ['dependent_history', 'Selective, checks history'], ['dependent', 'Selective, ignores history'], ['global_history', 'Global, checks history'], ['global', 'Global, ignores history'],
];
export const STRATEGY: Record<string, string> = {
  alfa_top: 'Best price of ALFA', gamma_top: 'Best price of GAMMA', alfa_gamma_spread: 'Spread of ALFA and GAMMA', alfa_executions: 'ALFA trades of the last 2 ms',
};
const needs = (s: StrategyDecision): string => `needs ${[...new Set(s.inputs.map((i) => PARTITIONS[i.partition]))].join(' and ')}${s.inputs.some((i) => i.window_ns) ? ' with complete trade history' : ''}`;

export function Strategies({ view, policy, selected, onSelect }: { view: View; policy: Policy; selected: string | null; onSelect: (name: string) => void }) {
  return (
    <ul className="strategies">
      {view.strategies.map((s) => {
        const why = s.refusal[policy];
        return (
          <li key={s.name}>
            <button aria-pressed={selected === s.name} onClick={() => onSelect(s.name)}>
              <span><strong>{STRATEGY[s.name] ?? s.name}</strong><br /><span className="muted fine">{needs(s)}</span></span>
              <span className={why === 'none' ? 'good' : 'warn'}>{why === 'none' ? '● may act' : '‖ paused'}</span>
            </button>
          </li>
        );
      })}
    </ul>
  );
}

export function StrategyDetail({ view, policy, name }: { view: View; policy: Policy; name: string }) {
  const s = view.strategies.find((x) => x.name === name);
  if (!s) return null;
  const why = s.refusal[policy];
  return (
    <>
      <h3>{STRATEGY[s.name] ?? s.name}</h3>
      <p className="small">{why === 'none' ? 'May act: every input it depends on is complete, current and trading.' : `Paused: ${reason(why)}.`}</p>
      {s.inputs.map((i) => {
        const g = view.gate[i.partition]!;
        const start = g.exchange_ns - i.window_ns;
        const short = i.window_ns > 0 && start < g.history_from_ns;
        return (
          <dl className="facts" key={`${i.partition}/${i.instrument}`}>
            <dt>Depends on</dt><dd>partition {PARTITIONS[i.partition]}, {g.state}</dd>
            <dt>Last verified</dt><dd>message {whole(g.next - 1)}</dd>
            {g.gap_count > 0 && <><dt>Missing</dt><dd>from message {whole(g.gap_first)}, {whole(g.gap_count)} in a row</dd></>}
            {i.window_ns > 0 && <><dt>History</dt><dd>{short ? `needs ${nanoseconds(i.window_ns)}, complete only for the last ${nanoseconds(Math.max(0, g.exchange_ns - g.history_from_ns))}. A snapshot restores the book, not the trades before it.` : `complete for its ${nanoseconds(i.window_ns)} window`}</dd></>}
            {NEXT_ACTION[g.state] && <><dt>Recovery</dt><dd>{NEXT_ACTION[g.state]!.replace('Next: ', '')}</dd></>}
            {short && g.state === 'READY' && <><dt>Next</dt><dd>acts again once {nanoseconds(g.history_from_ns - start)} more trade history has arrived</dd></>}
          </dl>
        );
      })}
    </>
  );
}

// ---- The stage ----

const SPEEDS = [['50', '50 inputs/s'], ['200', '200 inputs/s'], ['1000', '1,000 inputs/s'], ['5000', '5,000 inputs/s']] as const;

export function Stage({ preset, args, partition = 0, compact, children }: { preset: Preset; args: string; partition?: number; compact?: boolean; children?: (view: View) => React.ReactNode }) {
  const phase = useStore(recording, (r) => r.phase);
  const view = useStore(recording, (r) => r.view);
  const failure = useStore(recording, (r) => r.failure);
  const playing = useStore(recording, (r) => r.playing);
  const speed = useStore(recording, (r) => r.speed);
  const total = useStore(recording, (r) => r.inputs);
  const origin = useStore(recording, (r) => r.origin);
  const broken = useStore(engineState, (e) => e.phase === 'failed');
  const start = useCallback(() => record(args, preset.faults, 'incident'), [args, preset]);
  const announced = useMemo(() => (view ? `Input ${view.position}. ${view.partitions.map((p, i) => `Partition ${PARTITIONS[i]} ${p.state.toLowerCase()}`).join(', ')}.` : ''), [view]);

  if (broken && !view) return <div className="stage"><p className="muted small">The recording returns when the engine runs again.</p></div>;
  if (phase === 'failed') {
    return <div className="stage"><Failed failure={failure!} what="The recording cannot be shown" retry={() => void start()} retryLabel="Record again" /></div>;
  }
  if (!view) return <div className="stage" style={{ minHeight: compact ? 420 : 520 }} aria-busy="true"><p className="muted small">Starting the engine and recording the session…</p></div>;
  return (
    <div className="stage">
      <p className="fine muted">{origin === 'simulated' ? 'Simulated session, recorded in this browser by the same C++ sources as the native engine.' : 'Imported recording.'} Playback time is not a latency measurement.</p>
      <Lanes view={view} partition={partition} />
      <ul className="legend">{LANE_KEYS.map((k) => <li key={k.name}><svg viewBox="0 0 20 12" aria-hidden="true">{k.mark}</svg>{k.name}</li>)}</ul>
      <Timeline view={view} />
      <div className="transport">
        <button className="primary" onClick={() => (playing ? pause() : play())}>{playing ? 'Pause' : view.position >= total ? 'Play from the start' : 'Play'}</button>
        <button onClick={() => void step(-1)} disabled={view.position === 0}>−1<span className="hidden"> input</span></button>
        <button onClick={() => void step(1)} disabled={view.position >= total}>+1<span className="hidden"> input</span></button>
        <button onClick={() => void nextChange(-1)} disabled={view.position === 0}>Previous change</button>
        <button onClick={() => void nextChange(1)} disabled={view.position >= total}>Next change</button>
        <button onClick={() => { pause(); void go(0); }} disabled={view.position === 0}>Rewind</button>
        <Choice label="Speed" value={String(speed) as (typeof SPEEDS)[number][0]} options={SPEEDS} onChange={(v) => recording.set({ speed: Number(v) })} />
      </div>
      <RepairSteps state={view.partitions[partition]!.state} partition={partition} />
      <div className="workings">
        <div className="feeds">{view.partitions.map((_, i) => <Feed key={i} view={view} partition={i} end={total} />)}</div>
        <div className="consumers">{children?.(view)}</div>
      </div>
      <Announce>{announced}</Announce>
    </div>
  );
}

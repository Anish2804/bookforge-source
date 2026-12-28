// A recovery run recorded in the worker, and the reader's position in it.
//
// Navigation is latest-wins: one move is in flight, and only the newest request waits behind it.
// A fast scrub therefore skips positions; it never builds a queue of stale ones.
import { type Failure, ask, engineState, failureOf, generateTrace, lines, openArchive, text } from './engine';
import { Store } from './store';

export type FeedState = 'COLD' | 'WARMING' | 'READY' | 'SUSPECT' | 'REPAIRING' | 'REBUILDING' | 'FAILED' | 'STOPPED';
export interface Transition {
  position: number;
  at_ns: number;
  partition: number;
  from: FeedState;
  to: FeedState;
  cause: string;
  next: number;
}
interface BookLevel {
  price: string;
  quantity: string;
  orders: [string, string][];
}
interface InstrumentState {
  top: [number, number, number, number] | null;
  orders: number;
  book?: { bids: BookLevel[]; asks: BookLevel[] };
}
export interface PartitionState {
  session: string;
  state: FeedState;
  cause: string;
  generation: number;
  next: number;
  missing: number;
  instruments: InstrumentState[];
}
interface PartitionInputs {
  state: FeedState;
  cause: string;
  next: number;
  gap_first: number;
  gap_count: number;
  heard_ns: number;
  exchange_ns: number;
  history_from_ns: number;
  trading: boolean[];
}
export type Policy = 'global' | 'dependent' | 'dependent_history' | 'global_history';
export interface StrategyDecision {
  name: string;
  inputs: { partition: number; instrument: number; window_ns: number }[];
  refusal: Record<Policy, string>;
}
export interface View {
  position: number;
  at_ns: number;
  partitions: PartitionState[];
  gate: PartitionInputs[];
  strategies: StrategyDecision[];
}
export interface Input {
  ordinal: number;
  at_ns: number;
  kind: 'datagram' | 'retransmit' | 'snapshot' | 'timer' | string;
  partition: number;
  line: number;
  bytes: number;
  frame?: 'data' | 'heartbeat' | 'end';
  first?: number;
  count?: number;
}
interface Report {
  partitions: { state_matches_truth: boolean; published: number; retransmits_requested: number; snapshots_requested: number; snapshots_applied: number; conflicts: number }[];
  policies: Record<Policy, Record<string, { blocked_ns: Record<string, number> }>>;
}
interface Recording {
  phase: 'empty' | 'recording' | 'ready' | 'failed';
  failure: Failure | null;
  origin: 'simulated' | 'archive';
  faults: string[];
  inputs: number;
  end_ns: number;
  instruments: string[][];
  transitions: Transition[];
  report: Report | null;
  view: View | null;
  playing: boolean;
  speed: number;
  /** Set only while the newest request has not been drawn. */
  wanted: number | null;
  journal: string;
}

export const recording = new Store<Recording>({
  phase: 'empty', failure: null, origin: 'simulated', faults: [], inputs: 0, end_ns: 0, instruments: [], transitions: [], report: null, view: null, playing: false, speed: 1000, wanted: null, journal: '',
});
export const viewAges: number[] = []; // ms from asking for a position to having it, newest last

const SEED = 1;
const PAGE = 500; // the most the engine lists in one answer
const pages = new Map<number, Promise<Input[]>>();
let instrument = '';
let journals = 0;
let moving = false;

type StateAnswer = Pick<View, 'position' | 'at_ns' | 'partitions'>;
type DecideAnswer = Pick<View, 'strategies'> & { partitions: PartitionInputs[] };

/** `args` are the generator settings of one simulated instrument. */
export async function record(args: string, faults: string[], startAt: 'incident' | 'start' = 'start'): Promise<void> {
  instrument = args;
  pause();
  recording.set({ phase: 'recording', failure: null, faults, origin: 'simulated' });
  try {
    const journal = `run-${++journals}`;
    const report = await ask<Report>(`${await labCommand(args)} journal=${journal} ${faults.map((f) => `fault=${f}`).join(' ')}`);
    await openJournal(journal, report);
    const first = recording.get().transitions.find((t) => t.from === 'READY' && t.to !== 'STOPPED');
    await go(startAt === 'incident' && first ? Math.max(0, first.position - 1) : 0);
  } catch (e) {
    recording.set({ phase: 'failed', failure: failureOf(e), view: null });
  }
}

// A restarted engine has an empty file system. The same settings give the same recording again.
let generation = 0;
engineState.subscribe(() => {
  if (engineState.get().generation === generation) return;
  generation = engineState.get().generation;
  pages.clear();
  const { origin, faults } = recording.get();
  recording.set({ phase: 'empty', view: null, playing: false, wanted: null });
  if (instrument && origin === 'simulated') void record(instrument, faults, 'incident');
});

async function labCommand(args: string): Promise<string> {
  const files = await Promise.all([0, 1, 2].map((i) => generateTrace(args, 100 * SEED + i, 6000)));
  return `lab ${files.map((f) => `trace=${f.path}`).join(' ')} seed=${SEED}`;
}

export async function importArchive(file: File): Promise<void> {
  pause();
  const before = recording.get();
  recording.set({ phase: 'recording', failure: null });
  try {
    const { root, header } = await openArchive(await file.arrayBuffer());
    if (!header.files.some((f) => f.path.startsWith('journal/'))) throw Object.assign(new Error('the archive holds no recorded session'), { code: 'nothing_recorded' });
    await openJournal(`${root}/journal`, null);
    recording.set({ origin: 'archive', faults: [] });
    await go(0);
  } catch (e) {
    // The previous recording is still open unless the engine itself failed.
    recording.set({ ...before, playing: false, phase: before.view && engineState.get().phase === 'ready' ? 'ready' : 'failed', failure: failureOf(e) });
  }
}

async function openJournal(journal: string, report: Report | null): Promise<void> {
  const info = await ask<{ inputs: number; partitions: string[][] }>(`open journal=${journal}`);
  const walked = lines<Transition | StateAnswer>(await text('step count=100000'));
  const end = walked.pop() as StateAnswer;
  while (end.position < info.inputs) {
    const more = lines<Transition | StateAnswer>(await text('step count=100000'));
    Object.assign(end, more.pop());
    walked.push(...more);
  }
  pages.clear();
  recording.set({ phase: 'ready', journal, inputs: info.inputs, end_ns: end.at_ns, instruments: info.partitions, transitions: walked as Transition[], report, view: null });
}

async function read(position: number): Promise<View> {
  const [, state, gate] = await Promise.all([ask(`seek position=${position}`), ask<StateAnswer>('state'), ask<DecideAnswer>('decide')]);
  return { ...state, gate: gate.partitions, strategies: gate.strategies };
}

export async function go(position: number): Promise<void> {
  const { inputs, phase } = recording.get();
  if (phase !== 'ready') return;
  recording.set({ wanted: Math.max(0, Math.min(inputs, Math.round(position))) });
  if (moving) return;
  moving = true;
  try {
    for (let to = recording.get().wanted; to !== null; to = recording.get().wanted) {
      const asked = performance.now();
      const view = await read(to);
      if (viewAges.push(performance.now() - asked) > 2000) viewAges.shift();
      recording.set({ view, wanted: recording.get().wanted === to ? null : recording.get().wanted });
    }
  } catch (e) {
    recording.set({ phase: 'failed', failure: failureOf(e), playing: false, wanted: null });
  } finally {
    moving = false;
  }
}

export const step = (by: number): Promise<void> => {
  pause();
  return go((recording.get().wanted ?? recording.get().view?.position ?? 0) + by);
};
export function nextChange(direction: 1 | -1): Promise<void> {
  const at = recording.get().view?.position ?? 0;
  const { transitions, inputs } = recording.get();
  const positions = transitions.map((t) => t.position);
  pause();
  return go(direction > 0 ? (positions.find((p) => p > at) ?? inputs) : (positions.findLast((p) => p < at) ?? 0));
}

let frame = 0;
export function play(): void {
  const { phase, view, inputs } = recording.get();
  if (phase !== 'ready' || !view) return;
  cancelAnimationFrame(frame);
  recording.set({ playing: true });
  let at = view.position >= inputs ? 0 : view.position;
  let last = performance.now();
  const tick = (now: number): void => {
    const r = recording.get();
    if (!r.playing || r.phase !== 'ready') return;
    // After a stall playback continues from where it was; it does not jump to catch up.
    at = Math.min(r.inputs, at + (r.speed * Math.min(now - last, 100)) / 1000);
    last = now;
    if (Math.floor(at) !== r.view?.position && !moving) void go(Math.floor(at));
    if (at >= r.inputs) pause();
    else frame = requestAnimationFrame(tick);
  };
  frame = requestAnimationFrame(tick);
}
export function pause(): void {
  cancelAnimationFrame(frame);
  if (recording.get().playing) recording.set({ playing: false });
}

/** Inputs [from, to). Pages stay cached until another journal opens. */
export async function inputs(from: number, to: number): Promise<Input[]> {
  const wanted: Promise<Input[]>[] = [];
  for (let page = Math.floor(from / PAGE); page * PAGE < Math.min(to, recording.get().inputs); ++page) {
    let found = pages.get(page);
    if (!found) {
      found = ask<{ items: Input[] }>(`inputs from=${page * PAGE} count=${PAGE}`).then((x) => x.items);
      pages.set(page, found);
      found.catch(() => pages.delete(page));
    }
    wanted.push(found);
  }
  return (await Promise.all(wanted)).flat().filter((x) => x.ordinal >= from && x.ordinal < to);
}

export interface Comparison {
  partition: number;
  message: number;
  verdict: 'identical' | 'different' | 'unavailable';
  detail: string;
}

/**
 * Compares the book here with the book of an undisturbed run of the same session, after the same
 * message. Both runs group messages into packets, so the runs meet at the next shared boundary.
 */
export async function compareWithClean(partition: number): Promise<Comparison> {
  pause();
  const { journal, view, origin } = recording.get();
  const p = view?.partitions[partition];
  if (!view || !p || origin !== 'simulated') return { partition, message: 0, verdict: 'unavailable', detail: 'An imported recording comes without the undisturbed session.' };
  if (p.next <= 1) return { partition, message: 0, verdict: 'unavailable', detail: 'No message has been applied yet.' };
  const clean = `clean-${++journals}`;
  try {
    await ask(`${await labCommand(instrument)} journal=${clean}`);
    let message = p.next - 1;
    let here = p;
    for (let tries = 0; tries < 200; ++tries) {
      await ask(`open journal=${clean}`);
      await ask(`seek partition=${partition} session=${p.session} sequence=${message}`);
      const reference = (await ask<StateAnswer>('state books=1')).partitions[partition]!;
      await ask(`open journal=${journal}`);
      await ask(`seek partition=${partition} session=${p.session} sequence=${message}`);
      here = (await ask<StateAnswer>('state books=1')).partitions[partition]!;
      if (here.next === reference.next) {
        const same = JSON.stringify(here.instruments) === JSON.stringify(reference.instruments);
        const orders = here.instruments.reduce((n, x) => n + x.orders, 0);
        return { partition, message: here.next - 1, verdict: same ? 'identical' : 'different',
          detail: same ? `${orders} orders on ${here.instruments.length === 1 ? 'one book' : `${here.instruments.length} books`} agree in price, quantity and queue position.` : 'The books differ. This would be a defect.' };
      }
      message = Math.max(here.next, reference.next) - 1;
    }
    return { partition, message, verdict: 'unavailable', detail: 'The two runs share no packet boundary near this message.' };
  } catch (e) {
    return { partition, message: p.next - 1, verdict: 'unavailable', detail: failureOf(e).message };
  } finally {
    if (engineState.get().phase === 'ready') {
      await ask(`open journal=${journal}`).catch(() => undefined);
      await go(view.position);
    }
  }
}

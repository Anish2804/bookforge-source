// The session every book screen works on: a workload, a seed, and the events generated from them.
import type { Summary } from './data';
import { type Generated, ask, engineState, generateTrace } from './engine';
import { DEMONSTRATION, settings } from './settings';
import { useStore } from './store';
import { type Loaded, useLoaded } from './data';

export const EVENTS = 6000;
export interface MarketEvent {
  seq: number;
  at_ns: number;
  kind: 'add' | 'execute' | 'cancel' | 'delete' | 'replace' | 'trade' | 'clear' | 'status' | 'control';
  id?: string;
  new_id?: string;
  side?: 'bid' | 'ask';
  price?: number;
  quantity?: number;
}
export interface SessionSpec {
  name: string;
  args: string;
  values: Record<string, number>;
  budget: number;
}
/** Reserved workloads belong to the final test. Offering them here would invite choices based on them. */
export const offered = (data: Summary): string[] => [DEMONSTRATION, ...Object.keys(data.workloads).filter((n) => !data.splits.reserved_regimes.includes(n))];
export function sessionSpec(data: Summary, name: string): SessionSpec {
  const w = offered(data).includes(name) ? data.workloads[name] : undefined;
  const args = w?.args ?? data.instrument;
  return {
    name: w ? name : DEMONSTRATION, args, values: Object.fromEntries(args.split(' ').map((x) => x.split('=')).map(([k, v]) => [k!, Number(v)])),
    budget: (w?.memory_budget_mib ?? 64) * 2 ** 20,
  };
}

export interface Session extends Generated {
  spec: SessionSpec;
  seed: number;
}
export function useSession(data: Summary): Loaded<Session> {
  const name = useStore(settings, (s) => s.session);
  const seed = useStore(settings, (s) => s.seed);
  const generation = useStore(engineState, (e) => e.generation);
  const spec = sessionSpec(data, name);
  return useLoaded(async () => ({ ...(await generateTrace(spec.args, seed, EVENTS)), spec, seed }), `${spec.name}/${seed}/${generation}`);
}

export const eventsPage = (path: string, from: number, count: number): Promise<{ total: number; items: MarketEvent[] }> => ask(`events trace=${path} from=${from} count=${count}`);

export function describe(e: MarketEvent): string {
  const n = (x: number | undefined): string => (x ?? 0).toLocaleString('en-GB');
  switch (e.kind) {
    case 'add': return `Add ${e.side} ${n(e.quantity)} at ${n(e.price)}, order ${e.id}`;
    case 'execute': return `Execute ${n(e.quantity)} of order ${e.id}`;
    case 'cancel': return `Cancel ${n(e.quantity)} of order ${e.id}`;
    case 'delete': return `Delete order ${e.id}`;
    case 'replace': return `Replace order ${e.id} by ${e.new_id}: ${n(e.quantity)} at ${n(e.price)}`;
    case 'trade': return `Trade report, ${n(e.quantity)} at ${n(e.price)}`;
    case 'clear': return 'Clear the book';
    default: return 'Control message, no change to the book';
  }
}

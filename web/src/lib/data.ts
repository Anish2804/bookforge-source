import { useCallback, useEffect, useRef, useState } from 'react';
import { type Failure, failureOf } from './engine';

export interface Source {
  file: string;
  command: string;
  recorded_utc: string;
  commit: string;
  uncommitted_changes: boolean;
}
export interface Ratio {
  ratio: number;
  ci95: [number, number];
  n: number;
}
type Quantiles = Record<'p50' | 'p95' | 'p99' | 'p99.9' | 'p99.99' | 'max', number>;
export interface SubjectStats {
  throughput_ns_per_event: { median: number; min: number; max: number };
  throughput_m_per_s: number;
  latency_ns: Quantiles;
  latency_samples: number;
  book_bytes: number;
  allocations: number;
  vs_B2: { throughput_time: Ratio; p99: Ratio };
}
export interface Measured {
  ns_per_event: number;
  p99_ns: number;
  'p99.9_ns': number;
  book_bytes: number;
}
export type Objective = 'throughput' | 'p99';
interface HoldoutObjective {
  selected: string;
  policy: Record<string, string>;
  strongest_eligible_baseline: string;
  ratio: Ratio;
  verdict: string;
  vs_B2_ignoring_budget: Ratio;
  regret_percent: number | null;
}
export interface Workload {
  args: string;
  description: string;
  live: number;
  max_orders: number;
  price_lo: number;
  price_hi: number;
  id_stride: number;
  mix: Record<string, number>;
  memory_budget_mib: number;
}
export interface Summary {
  schema: string;
  machine: { cpu_model: string; governor: string; kernel: string; caches: Record<string, string>; hardware_counters: string; on_ac_power: string };
  workloads: Record<string, Workload>;
  instrument: string;
  splits: { reserved_regimes: string[]; splits: Record<'train' | 'validation' | 'holdout', { regimes: string[]; seeds: number[] }> };
  scenarios: Record<string, string[]>;
  calibration: { source: Source; ns_per_tick: number; empty_bracket_ns: number };
  baseline: { source: Source; campaign: string; stats: Record<string, SubjectStats> };
  holdout: { source: Source; selection: string; protocol: { targets: { improvement_percent_in_predeclared_regime: number } }; findings: { predeclared_regime: { regime: string; throughput: Ratio } }; regimes: Record<string, { seen: boolean; trials: number; median: Record<string, Measured>; objectives: Record<Objective, HoldoutObjective> }> };
  recovery: { source: Source; runs: number; scenarios: number; evaluations: number; allowed: number; unsafe_allows: number; native: Record<'gap' | 'snapshot', { trials: number; live_orders: number; ns: { p50: number; p95: number; p99: number; max: number }; target_p99_ns: number; result: string }> };
  pause: { source: Source; window_ms: number; table: { scenario: string; policy: string; runs: number; blocked_strategy_ms: number; wrong_history_allows: number }[] };
  seeks: { source: Source; intervals: { every: number; inputs: number; journal_bytes: number; checkpoint_bytes: number; seeks: number; seek_ns: { p50: number; p99: number } }[] };
  journal: { source: Source; kills: number; full_disk: Record<'direct' | 'background', { acknowledged: number; readable: number }> };
  engine: {
    source: Source;
    capacity: { messages_per_s: number; engine_vs_hand_time: Record<string, Ratio> };
    view: { rate: number; median_of_blocks_ns: Record<string, Quantiles>; queue_wait_ns: Quantiles; target: string };
    load_curve: { load_percent: number; rate: number; stable: boolean; ns: Quantiles }[];
    observer: Record<string, Record<string, Record<'p99' | 'p99.9', Ratio & { verdict: string }>>>;
    scaling: Record<string, { messages_per_s: number; speedup: Ratio; target?: number; verdict?: string }>;
    udp: { sustainable_per_s: number; rate: number; offered: number; lost: number; ns: Quantiles; verdict: string };
    journal: { worst_ratio: number; journal_bytes_per_message: number; commit_max_ms: number; messages_at_risk: number; verdict: string };
    memory: Record<'engine' | 'hand', { bytes_per_live_order: number; book_bytes: number; live_orders: number; verdict: string }>;
    idle: { cpu_percent: number[]; verdict: string };
  };
  tail: { source: Source; rate: number; verdict: string; limit_ns: Record<'p50' | 'p95' | 'p99' | 'p99.9', number>; subjects: Record<'engine' | 'hand' | 'control', Quantiles & { p75: number; p90: number; mean: number }>; causes: Record<'start' | 'outside' | 'inside' | 'slow', number> };
  drive_verdict: string;
  io: { source: Source; journal: { append_max_ns: Record<'direct' | 'ring', number>; durable_p50_ns: Record<'direct' | 'ring', number> }; receive: { verdict: string; batch_over_single: Record<string, Ratio>; ns_per_datagram: Record<string, { single: number; batch: number }> } };
  generalization: { source: Source; targets: Record<Objective, Record<'safe' | 'useful' | 'better_than_before' | 'regret', string>>; regimes: Record<string, { group: 'within' | 'beyond' | 'known'; objectives: Record<Objective, { layout: string; opponent: string; ratio: Ratio }> }> };
  engine_counters: { source: Source; cycles_engine_vs_hand: Record<string, Ratio>; per_message: Record<'engine' | 'hand', Record<string, Record<string, number>>> };
  counters: { source: Source; regimes: Record<string, { layout: string; cycles: Ratio; events: Record<string, Record<string, number>> }> };
  service: { source: Source; target: { readers: number; p95_ms: number; p99_ms: number; status: string } };
  browser: { source: Source; parity: Record<string, number>; browsers: { browser: string; status: string; latency_ms: Record<string, unknown> | null }[] };
  differential: { source: Source; seeds: number; transitions: number; mismatches: number };
  datasets: {
    generator: Source;
    workloads: Record<string, { events: number; prefill: number; live_orders: number; sha256: string }>;
    audit: Source;
    lab: Record<string, unknown>;
    mapping: { parquet: { rejected_for: string; reason: string; used_for: string }; itch: { messages: number; note: string } };
    ground_truth: Record<string, boolean>;
  };
  requirements: { id: string; requirement: string; status: string; limitation: string; evidence: string | null }[];
}
export interface RaceRegime {
  accounting: { level3: { valid: number; eligible: number; ineligible: Record<string, number>; screened: number; semifinalists: number; finalists: number } };
  model: { spearman: number; mape_percent: number; regret_percent_model_top1: number };
  semifinalists: string[];
  finalists: Record<string, Record<string, string | number>>;
  selected: Record<Objective, { winner: string; leader: string; tied: string[]; against_leader: Record<string, Ratio>; vs_B2: Ratio; vs_tuned_B2: Ratio }>;
  /** [ns per event, p99 ns, book bytes, p99.9 ns] */
  screen: { level3: Record<string, [number, number, number, number]> };
  predicted_ns: Record<string, number> | null;
}
export interface Race {
  schema: string;
  source: Source;
  runs: { executed: number };
  drift: { limit_percent: number; exceeded: unknown[] };
  training: { source: Source; observations: number; leave_one_regime_out: Record<string, { mape_percent: number; spearman: number }> };
  regimes: Record<string, RaceRegime>;
}
export interface Runs {
  schema: string;
  campaign: string;
  source: { commit: string };
  histogram: Record<string, [number, number][]>;
  trials: { block: number; position: number; subject: string; mode: 'throughput' | 'latency'; ns_per_event: number | null; p50: number | null; p99: number | null; 'p99.9': number | null }[];
  pareto: { frozen_utc: string; selection: string; regimes: Record<string, ({ layout: string } & Measured)[]>; policies: Record<string, Record<string, string>> };
}
export interface Rejection {
  code: string;
  reason: string;
}
export interface Layouts {
  schema: string;
  axes: Record<string, string[]>;
  eight: string[];
  layouts: { id: string; policy: string[]; code: string; rejection: Rejection | null; browser: Rejection | null }[];
}
interface Files {
  summary: Summary;
  race: Race;
  runs: Runs;
  layouts: Layouts;
}

const SCHEMA = 'bf.web.v1';
const cache = new Map<string, Promise<unknown>>();

export function load<K extends keyof Files>(name: K): Promise<Files[K]> {
  let found = cache.get(name) as Promise<Files[K]> | undefined;
  if (!found) {
    found = (async () => {
      const answer = await fetch(`evidence/${name}.json`).catch(() => {
        throw Object.assign(new Error(`the ${name} data could not be fetched; the site is not reachable`), { code: 'offline' });
      });
      if (!answer.ok) throw Object.assign(new Error(`the ${name} data is missing from this site (${answer.status})`), { code: 'not_found' });
      const data = await answer.json().catch(() => {
        throw Object.assign(new Error(`the ${name} data is damaged`), { code: 'damaged_data' });
      }) as Files[K];
      if (data.schema !== SCHEMA) throw Object.assign(new Error(`the ${name} data has schema ${data.schema}; this page reads ${SCHEMA}`), { code: 'version_mismatch' });
      return data;
    })();
    cache.set(name, found);
    found.catch(() => cache.delete(name));
  }
  return found;
}

export interface Loaded<T> {
  data: T | null;
  failure: Failure | null;
  busy: boolean;
  retry: () => void;
}

/** Keeps the previous data while newer data loads, and ignores answers that arrive out of date. */
export function useLoaded<T>(run: () => Promise<T>, key: string): Loaded<T> {
  const [state, setState] = useState<{ data: T | null; failure: Failure | null; busy: boolean }>({ data: null, failure: null, busy: true });
  const [attempt, setAttempt] = useState(0);
  const latest = useRef(run);
  latest.current = run;
  useEffect(() => {
    let current = true;
    setState((s) => ({ ...s, busy: true }));
    latest.current().then(
      (data) => current && setState({ data, failure: null, busy: false }),
      (e: unknown) => current && setState({ data: null, failure: failureOf(e), busy: false }),
    );
    return () => {
      current = false;
    };
  }, [key, attempt]);
  return { ...state, retry: useCallback(() => setAttempt((n) => n + 1), []) };
}
export const useData = <K extends keyof Files>(name: K): Loaded<Files[K]> => useLoaded(() => load(name), name);

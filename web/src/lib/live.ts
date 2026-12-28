// The local service, available only when it serves this page and the reader signed in to it.
import { type Failure, failureOf } from './engine';
import type { PartitionState } from './recording';
import { choose, settings } from './settings';
import { Store } from './store';

interface Capabilities {
  api: string;
  mode: string;
  version: string;
  authenticated: boolean;
  job_modes: { screen: boolean; recovery: boolean };
  scenarios: string[];
  limits: Record<string, number>;
  measurement: { mains_power: boolean; hardware_counters: boolean };
}
export interface Job {
  id: string;
  campaign_id: string;
  state: 'queued' | 'running' | 'succeeded' | 'failed' | 'cancelled';
  attempt: number;
  done: number;
  total: number;
  estimate_s: number | null;
  cancel_requested: boolean;
  created_at: string;
  error_code: string | null;
  request: { mode: 'screen' | 'recovery'; candidate_ids?: string[]; dataset_id: string; scenario?: string; seed?: number; repetitions?: number };
  run_ids: string[];
}
export interface Dataset {
  id: string;
  kind: 'events' | 'recovery';
  profile: Record<string, unknown>;
  origin: string;
  split: string;
  row_count: number;
}
interface Page<T> {
  items: T[];
  total: number;
}
interface Metric {
  name: string;
  unit: string;
  value: number | null;
  missing_reason: string | null;
}

/** `absent` means this site has no service, which is the normal case for the published page. */
export const live = new Store<{ phase: 'unknown' | 'absent' | 'signed_out' | 'connected' | 'lost'; capabilities: Capabilities | null; failure: Failure | null; csrf: string }>({
  phase: 'unknown', capabilities: null, failure: null, csrf: '',
});

const fail = (code: string, message: string): Error => Object.assign(new Error(message), { code });

async function call<T>(path: string, init: RequestInit = {}): Promise<T> {
  const answer = await fetch(new URL(`api/v1/${path}`, document.baseURI), { credentials: 'same-origin', ...init }).catch(() => {
    if (live.get().phase === 'connected') live.set({ phase: 'lost', failure: { code: 'offline', message: 'the local service does not answer' } });
    throw fail('offline', 'the local service does not answer');
  });
  if (!answer.headers.get('content-type')?.startsWith('application/json')) throw fail('absent', 'this site has no local service');
  const body = (await answer.json()) as T & { error?: { code: string; message: string } };
  if (!answer.ok) {
    if (answer.status === 401) {
      live.set({ phase: 'signed_out' });
      if (settings.get().mode === 'live') choose({ mode: 'explore' });
    }
    throw fail(body.error?.code ?? `http_${answer.status}`, body.error?.message ?? 'the service refused the request');
  }
  return body;
}

/** Looks for a service beside this page. */
export async function detect(): Promise<void> {
  try {
    // A static copy of the page says so itself, instead of asking for an API that is not there.
    const site = await fetch('service.json', { cache: 'no-store' });
    if (site.ok && !((await site.json()) as { service: boolean }).service) return live.set({ phase: 'absent', failure: null });
    const capabilities = await call<Capabilities>('capabilities');
    if (capabilities.api !== 'v1') throw fail('version_mismatch', `the service speaks ${capabilities.api}, this page speaks v1`);
    if (!capabilities.authenticated) return live.set({ phase: 'signed_out', capabilities, failure: null });
    const session = await call<{ csrf_token: string }>('session', { method: 'POST' });
    live.set({ phase: 'connected', capabilities, failure: null, csrf: session.csrf_token });
  } catch (e) {
    const failure = failureOf(e);
    live.set({ phase: live.get().phase === 'connected' || live.get().phase === 'lost' ? 'lost' : 'absent', failure });
  }
}

export async function signIn(token: string): Promise<void> {
  const session = await call<{ csrf_token: string }>('session', { method: 'POST', headers: { Authorization: `Bearer ${token}` } });
  live.set({ phase: 'connected', csrf: session.csrf_token, failure: null, capabilities: await call<Capabilities>('capabilities') });
}

const post = <T>(path: string, body?: unknown, headers: Record<string, string> = {}): Promise<T> =>
  call(path, { method: 'POST', headers: { 'X-CSRF-Token': live.get().csrf, ...(body === undefined ? {} : { 'Content-Type': 'application/json' }), ...headers }, ...(body === undefined ? {} : { body: JSON.stringify(body) }) });

export const jobs = (): Promise<Page<Job>> => call('jobs?limit=25');
export const job = (id: string): Promise<Job> => call(`jobs/${id}`);
export const cancelJob = (id: string): Promise<Job> => post(`jobs/${id}/cancel`);
export const runMetrics = (id: string): Promise<{ items: Metric[] }> => call(`runs/${id}/metrics`);
export const recoveryRuns = (): Promise<Page<{ id: string; seed: number; finished_at: string; parameters: { scenario?: string; inputs?: number } }>> => call('runs?mode=recovery&limit=25');
export async function datasets(kind: Dataset['kind']): Promise<Dataset[]> {
  const out: Dataset[] = [];
  let cursor: string | null = '';
  while (cursor !== null) {
    const page: Page<Dataset> & { next_cursor: string | null } = await call(`datasets?limit=100${cursor ? `&cursor=${encodeURIComponent(cursor)}` : ''}`);
    out.push(...page.items);
    cursor = page.next_cursor;
  }
  return out.filter((d) => d.kind === kind && d.split !== 'holdout');
}

const ENGINE_LAYOUT = 'L167'; // recovery runs always use the engine's own book

/** Starts one job in a campaign of its own. The key makes a repeated click harmless. */
export async function startJob(request: Job['request'], key: string): Promise<Job> {
  const screen = request.mode === 'screen';
  const campaign = await post<{ id: string }>('campaigns', {
    name: `${screen ? 'Screen' : 'Recovery'} from the page`, objective: screen ? 'throughput' : 'recovery', dataset_ids: [request.dataset_id], candidate_ids: request.candidate_ids ?? [ENGINE_LAYOUT], seed: request.seed ?? 1,
  });
  return post(`campaigns/${campaign.id}/jobs`, request, { 'Idempotency-Key': key });
}
/** Runs an interrupted or failed job again under the same campaign. */
export const repeatJob = (j: Job, key: string): Promise<Job> => post(`campaigns/${j.campaign_id}/jobs`, j.request, { 'Idempotency-Key': key });

/** Follows a job. The browser reconnects by itself and continues after the last event it saw. */
export function followJob(id: string, onChange: () => void): () => void {
  const stream = new EventSource(new URL(`api/v1/jobs/${id}/stream`, document.baseURI));
  for (const kind of ['snapshot', 'state', 'progress', 'cancel']) stream.addEventListener(kind, onChange);
  stream.onerror = onChange;
  return () => stream.close();
}

export interface Frame {
  schema: string;
  sequence: number;
  dropped: number;
  refresh: number;
  inputs: number;
  view: { position: number; at_ns: number; partitions: PartitionState[] };
}

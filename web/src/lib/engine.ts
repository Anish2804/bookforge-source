// The page's only access to the compiled engine. It starts on first use and can be restarted after
// a failure; `generation` tells holders of files inside the old module that those are gone.
import { Store } from './store';

interface About {
  kernels: string[];
  load_ms: number;
}
interface Client {
  about: About;
  open(buffer: ArrayBuffer): Promise<{ root: string; header: ArchiveHeader }>;
  read(path: string): Promise<Uint8Array<ArrayBuffer>>;
  text(command: string): Promise<string>;
  ask<T>(command: string): Promise<T>;
  close(): void;
}
interface ArchiveHeader {
  source_digest: string;
  synthetic: boolean;
  files: { path: string; bytes: number }[];
}
export interface Failure {
  code: string;
  message: string;
}

export const engineState = new Store<{ phase: 'idle' | 'loading' | 'ready' | 'failed'; failure: Failure | null; about: About | null; generation: number }>({
  phase: 'idle', failure: null, about: null, generation: 0,
});

const FATAL = new Set(['worker_failed', 'module_failed', 'version_mismatch', 'closed']);
let starting: Promise<Client> | null = null;

export function failureOf(e: unknown): Failure {
  if (e instanceof Error) return { code: 'code' in e && typeof e.code === 'string' ? e.code : 'internal', message: e.message };
  return { code: 'internal', message: String(e) };
}

async function start(): Promise<Client> {
  engineState.set({ phase: 'loading', failure: null });
  try {
    const url = new URL('engine/client.mjs', document.baseURI).href;
    const module: { Client: { start(): Promise<Client> } } = await import(/* @vite-ignore */ url);
    const client = await module.Client.start();
    engineState.set({ phase: 'ready', about: client.about });
    return client;
  } catch (e) {
    const failure = failureOf(e);
    if (e instanceof TypeError) Object.assign(failure, { code: 'not_loaded', message: 'the engine files could not be fetched' });
    engineState.set({ phase: 'failed', failure });
    throw Object.assign(new Error(failure.message), { code: failure.code });
  }
}

export function engine(): Promise<Client> {
  return (starting ??= start());
}

export async function restartEngine(): Promise<void> {
  const old = starting;
  starting = null;
  traces.clear();
  engineState.set({ generation: engineState.get().generation + 1 });
  await old?.then((c) => c.close(), () => undefined);
  await engine();
}

async function guarded<T>(run: (c: Client) => Promise<T>): Promise<T> {
  const client = await engine();
  try {
    return await run(client);
  } catch (e) {
    const failure = failureOf(e);
    if (FATAL.has(failure.code)) engineState.set({ phase: 'failed', failure });
    throw e;
  }
}
export const ask = <T>(command: string): Promise<T> => guarded((c) => c.ask<T>(command));
export const text = (command: string): Promise<string> => guarded((c) => c.text(command));
export const readFile = (path: string): Promise<Uint8Array<ArrayBuffer>> => guarded((c) => c.read(path));
export const openArchive = (buffer: ArrayBuffer): Promise<{ root: string; header: ArchiveHeader }> => guarded((c) => c.open(buffer));

/** One JSON value per line. */
export function lines<T>(answer: string): T[] {
  const out = answer.split('\n').filter(Boolean).map((x) => JSON.parse(x) as T & { error?: Failure });
  if (out[0]?.error) throw Object.assign(new Error(out[0].error.message), { code: out[0].error.code });
  return out;
}

// ---- Generated sessions ----

export interface Generated {
  path: string;
  events: number;
  prefill: number;
  live_orders: number;
}
const traces = new Map<string, Promise<Generated>>();

/** The same arguments give the same bytes as the native generator; the parity gate checks it. */
export function generateTrace(args: string, seed: number, events: number): Promise<Generated> {
  const key = `${args}/${seed}/${events}`;
  let found = traces.get(key);
  if (!found) {
    const path = `trace-${traces.size}.bfev`;
    found = ask<Omit<Generated, 'path'>>(`generate out=${path} seed=${seed} events=${events} ${args}`).then((g) => ({ ...g, path }));
    traces.set(key, found);
    found.catch(() => traces.delete(key));
  }
  return found;
}

// Runs in a real browser: behaviour of the worker, then latency seen by the page. Posts one result.
import { Client } from '/client.mjs';

const plan = await (await fetch('/plan')).json();
const checks = {};
const refusal = async (promise) => promise.then(() => 'accepted', (e) => e.code);

// No p99 from fewer than 500 samples.
async function sample(count, run) {
  const ms = [];
  for (let i = 0; i < count; ++i) {
    const start = performance.now();
    await run(i);
    ms.push(performance.now() - start);
  }
  ms.sort((a, b) => a - b);
  const at = (q) => ms[Math.min(ms.length - 1, Math.floor(q * ms.length))];
  return { samples: count, p50: at(0.5), p99: count >= 500 ? at(0.99) : null, max: ms.at(-1) };
}

async function run() {
  const navigation = performance.now();
  const client = await Client.start();
  const buffer = await (await fetch('/archive')).arrayBuffer();
  const fetched = performance.now();
  const opening = client.open(buffer);
  checks.archive_was_transferred = buffer.byteLength === 0;
  const { root } = await opening;
  const unpacked = performance.now();
  const info = await client.ask(`open journal=${root}/journal`);
  const opened = performance.now();
  await client.ask(`seek position=${plan.first_position}`);
  await client.ask('state books=1');
  const latency_ms = {
    module_load: client.about.load_ms, start_to_archive_received: fetched - navigation, archive_check_and_unpack: unpacked - fetched,
    journal_open: opened - unpacked, start_to_first_state: performance.now() - navigation,
  };
  checks.inputs = info.inputs === plan.inputs;

  const answers = [];
  for (const command of plan.commands) answers.push(await client.text(command));

  latency_ms.round_trip = await sample(1000, () => client.ask('digest'));
  latency_ms.seek = await sample(500, (i) => client.ask(`seek position=${plan.positions[i % plan.positions.length]}`));
  latency_ms.step_one = await sample(500, () => client.text('step'));

  const large = await (await fetch('/large')).arrayBuffer();
  const before = performance.now();
  const { root: second } = await client.open(large);
  latency_ms.large_archive_check_and_unpack = performance.now() - before;
  checks.large_inputs = (await client.ask(`open journal=${second}/journal`)).inputs === plan.large.inputs;
  latency_ms.large_seek = await sample(500, (i) => client.ask(`seek position=${plan.large.positions[i]}`));
  await client.ask(`open journal=${root}/journal`);

  // The page must stay responsive while the worker is busy.
  let longest = 0;
  let last = performance.now();
  let watching = true;
  const tick = () => {
    const now = performance.now();
    longest = Math.max(longest, now - last);
    last = now;
    if (watching) setTimeout(tick, 0);
  };
  tick();
  const busy = performance.now();
  await client.ask(`generate out=/k.bfev seed=1 events=200000 ${plan.workload}`);
  const kernels = [];
  for (const name of plan.kernels) kernels.push(await client.ask(`kernel name=${name} trace=/k.bfev reps=5`));
  latency_ms.longest_page_pause_while_worker_busy = longest;
  latency_ms.worker_busy = performance.now() - busy;
  watching = false;

  checks.other_version = await refusal(Client.start(undefined, 99)) === 'version_mismatch';
  checks.missing_worker = await refusal(Client.start(new URL('/absent.mjs', location.href))) === 'worker_failed';
  const damaged = await (await fetch('/archive')).arrayBuffer();
  new Uint8Array(damaged)[damaged.byteLength - 1] ^= 1;
  await client.ask(`generate out=read.bfev seed=1 events=50 ${plan.workload}`);
  checks.reads_a_file = new TextDecoder().decode((await client.read('read.bfev')).subarray(0, 8)) === 'BFEV0001';
  checks.missing_file = await refusal(client.read('absent.bfev')) === 'io_error';
  checks.damaged_archive = await refusal(client.open(damaged)) === 'damaged_archive';
  checks.still_usable_after_refusal = (await client.ask('info')).inputs === plan.inputs;
  const waiting = Array.from({ length: 70 }, () => refusal(client.ask('info')));
  client.close();
  const codes = await Promise.all(waiting);
  checks.bounded_queue = codes.filter((c) => c === 'busy').length === 6;
  checks.close_settles_pending = codes.filter((c) => c === 'closed').length === 64;
  checks.closed_refuses = await refusal(client.ask('info')) === 'closed';
  let resolution = Infinity;
  for (let i = 0, before = performance.now(); i < 200_000; ++i) {
    const now = performance.now();
    if (now > before) resolution = Math.min(resolution, now - before);
    before = now;
  }
  return { answers, latency_ms, timer_resolution_ms: resolution, kernels, checks };
}

const result = await run().catch((e) => ({ failure: `${e.code ?? ''} ${e.stack ?? e}` }));
await fetch('/result', { method: 'POST', body: JSON.stringify({ agent: navigator.userAgent, ...result }) });

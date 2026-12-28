// BF_WASM is the directory of the built module, BF_ARCHIVE a file written by `tools/bf export`.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { pathToFileURL } from 'node:url';

const base = pathToFileURL(`${process.env.BF_WASM}/`);
const { readArchive } = await import(new URL('archive.mjs', base));
const { API, Runtime } = await import(new URL('runtime.mjs', base));
const { default: createModule } = await import(new URL('bookforge.mjs', base));

const file = readFileSync(process.env.BF_ARCHIVE);
const original = () => file.buffer.slice(file.byteOffset, file.byteOffset + file.byteLength);
const code = (expected) => (e) => (assert.equal(e.code, expected, e.message), true);
const sha = (b) => createHash('sha256').update(b).digest();

function build(files, change = {}, tail = '') {
  const contents = files.map(([, c]) => Buffer.from(c));
  const table = files.map(([path], i) => ({ path, bytes: contents[i].length, sha256: sha(contents[i]).toString('hex') }));
  const header = Buffer.from(JSON.stringify({ format: 'bf.archive.v1', api: API, events: 'BFEV0001', journal: 'BFJRNL01', files: table, ...change }));
  const length = Buffer.alloc(4);
  length.writeUInt32LE(header.length);
  return new Uint8Array(Buffer.concat([Buffer.from('BFARCH01'), length, sha(header), header, ...contents, Buffer.from(tail)])).buffer;
}

test('an exported archive opens and its journal replays', async () => {
  const runtime = await Runtime.load(createModule);
  const header = await runtime.unpack(original(), '/a');
  assert.ok(header.files.length > 1);
  const info = JSON.parse(new TextDecoder().decode(runtime.call('open journal=/a/journal')));
  assert.ok(info.inputs > 0, JSON.stringify(info));
});

test('a single changed byte anywhere is noticed', async () => {
  const headerEnd = 44 + file.readUInt32LE(8);
  const step = Math.max(1, Math.floor(file.length / 40));
  const places = [0, 7, 8, 12, 43, 44, headerEnd - 1, headerEnd, file.length - 1];
  for (let at = headerEnd; at < file.length; at += step) places.push(at);
  for (const at of places) {
    const copy = original();
    new Uint8Array(copy)[at] ^= 1;
    await assert.rejects(readArchive(copy), code('damaged_archive'), `byte ${at}`);
  }
});

test('truncation and trailing bytes are noticed', async () => {
  for (const length of [0, 7, 43, 44, 200, file.length - 1]) await assert.rejects(readArchive(original().slice(0, length)), code('damaged_archive'), `length ${length}`);
  await assert.rejects(readArchive(build([['a', 'x']], {}, 'y')), code('damaged_archive'));
});

test('paths cannot leave the archive directory or repeat', async () => {
  assert.equal((await readArchive(build([['a/b.c', 'x']]))).files.length, 1);
  for (const path of ['/a', '../a', 'a/../b', 'a//b', './a', '', 'a/', 'a\\b', 'a b', 7]) await assert.rejects(readArchive(build([[path, 'x']])), code('damaged_archive'), String(path));
  await assert.rejects(readArchive(build([['a', 'x'], ['a', 'y']])), code('damaged_archive'));
});

test('another version is refused before anything is written', async () => {
  const runtime = await Runtime.load(createModule);
  for (const change of [{ format: 'bf.archive.v2' }, { api: API + 1 }, { journal: 'BFJRNL02' }, { events: 'BFEV0002' }, { api: undefined }]) {
    await assert.rejects(runtime.unpack(build([['a', 'x']], change), '/v'), code('version_mismatch'), JSON.stringify(change));
    assert.throws(() => runtime.list('/v'));
  }
  await runtime.unpack(build([['a', 'x']]), '/v');
  assert.deepEqual(runtime.list('/v'), ['a']);
});

test('a module of another version is refused', async () => {
  const other = async () => {
    const m = await createModule();
    const real = m._bf_call;
    m._bf_call = (p) => {
      const at = real(p);
      const text = new TextDecoder().decode(m.HEAPU8.subarray(at, at + m._bf_answer_size()));
      m.HEAPU8.set(new TextEncoder().encode(text.replace(`"api":${API}`, '"api":9')), at);
      return at;
    };
    return m;
  };
  await assert.rejects(Runtime.load(other), code('version_mismatch'));
});

test('after a trap the instance refuses further work', async () => {
  let module;
  const runtime = await Runtime.load(async () => (module = await createModule()));
  const working = module._bf_call;
  module._bf_call = () => { throw new WebAssembly.RuntimeError('unreachable'); };
  assert.throws(() => runtime.call('describe'), code('module_failed'));
  module._bf_call = working;  // answering again would not make its state trustworthy
  assert.throws(() => runtime.call('describe'), code('module_failed'));
});

test('an allocation that cannot succeed is an answer, not a trap', async () => {
  const runtime = await Runtime.load(createModule);
  const ask = (command) => JSON.parse(new TextDecoder().decode(runtime.call(command)));
  const wide = 'live=10 max_orders=64 half_width=60 near=1 price_lo=1 price_hi=4096 add=450 delete=250 execute_full=100 cancel_full=50 reduce=100 replace=50 id_stride=50000000';
  assert.equal(ask(`generate out=/wide.bfev seed=1 events=100 ${wide}`).events, 110);
  assert.equal(ask('kernel name=cand_DirectIds_DenseScan_LinkedQueue_JoinedRecords trace=/wide.bfev').error.code, 'insufficient_memory');
  assert.equal(ask('kernel name=B2 trace=/wide.bfev').events, 110);
});

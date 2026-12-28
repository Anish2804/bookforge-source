// The dedicated worker. A request is {id, op, ...}; its reply is {id, value} or {id, error}.
import createModule from './bookforge.mjs';
import { API, Runtime } from './runtime.mjs';

let runtime;
let archives = 0;

const operations = {
  async hello({ api }) {
    if (api !== API) throw Object.assign(new Error(`the page speaks version ${api}, its worker speaks version ${API}`), { code: 'version_mismatch' });
    const start = performance.now();
    runtime ??= await Runtime.load(createModule);
    return { ...runtime.about, load_ms: performance.now() - start };
  },
  async archive({ buffer }) {
    const root = `/archive-${++archives}`;
    return { root, header: await runtime.unpack(buffer, root) };
  },
  /** A file of the module's own file system, for downloads. */
  read({ path }) {
    return runtime.read(path);
  },
  call({ command }) {
    return runtime.call(command);
  },
};

// One request at a time: an archive is awaited while it is checked, and later calls depend on it.
let queue = Promise.resolve();
self.onmessage = ({ data }) => {
  queue = queue.then(async () => {
    try {
      if (!Object.hasOwn(operations, data.op)) throw new Error(`unknown request ${data.op}`);
      if (!runtime && data.op !== 'hello') throw Object.assign(new Error('say hello first'), { code: 'not_ready' });
      const value = await operations[data.op](data);
      self.postMessage({ id: data.id, value }, value instanceof Uint8Array ? [value.buffer] : []);
    } catch (e) {
      self.postMessage({ id: data.id, error: { code: e.code ?? 'internal', message: e.message } });
    }
  });
};

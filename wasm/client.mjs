// The page's side of the worker. Every method settles; closing or a crash rejects what is pending.
import { PortableError } from './archive.mjs';
import { API } from './runtime.mjs';

const MAX_PENDING = 64;

export class Client {
  #worker;
  #pending = new Map();
  #next = 1;
  #closed = null;

  static async start(url = new URL('./worker.mjs', import.meta.url), api = API) {
    const client = new Client();
    client.#worker = new Worker(url, { type: 'module' });
    client.#worker.onmessage = ({ data }) => {
      const { resolve, reject } = client.#pending.get(data.id);
      client.#pending.delete(data.id);
      if (data.error) reject(new PortableError(data.error.code, data.error.message));
      else resolve(data.value);
    };
    client.#worker.onerror = (e) => client.#stop(new PortableError('worker_failed', e.message || 'the worker could not start'));
    try {
      client.about = await client.#send({ op: 'hello', api });
    } catch (e) {
      client.close();
      throw e;
    }
    return client;
  }

  /** Takes ownership of `buffer`. */
  open(buffer) {
    return this.#send({ op: 'archive', buffer }, [buffer]);
  }
  read(path) {
    return this.#send({ op: 'read', path });
  }
  async text(command) {
    return new TextDecoder().decode(await this.#send({ op: 'call', command }));
  }
  /** For operations that answer with one JSON value. */
  async ask(command) {
    const answer = JSON.parse(await this.text(command));
    if (answer.error) throw new PortableError(answer.error.code, answer.error.message);
    return answer;
  }
  close() {
    this.#stop(new PortableError('closed', 'the worker was closed'));
  }

  #send(message, transfer = []) {
    if (this.#closed) return Promise.reject(this.#closed);
    if (this.#pending.size >= MAX_PENDING) return Promise.reject(new PortableError('busy', `${MAX_PENDING} requests are already waiting`));
    const id = this.#next++;
    return new Promise((resolve, reject) => {
      this.#pending.set(id, { resolve, reject });
      this.#worker.postMessage({ id, ...message }, transfer);
    });
  }
  #stop(reason) {
    this.#closed ??= reason;
    this.#worker.terminate();
    for (const { reject } of this.#pending.values()) reject(reason);
    this.#pending.clear();
  }
}

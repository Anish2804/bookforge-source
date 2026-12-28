// Owns one instance of the compiled module. Used by the worker, and by the parity gate under Node.
import { PortableError, readArchive } from './archive.mjs';

export const API = 1;
const FORMATS = { events: 'BFEV0001', journal: 'BFJRNL01' };

function mismatch(subject, found) {
  if (found.api !== API) return `${subject} speaks version ${found.api}, this page speaks version ${API}`;
  for (const [kind, format] of Object.entries(FORMATS))
    if (found[kind] !== format) return `${subject} uses ${kind} format ${found[kind]}, this page uses ${format}`;
  return null;
}

export class Runtime {
  #module;
  #failed = false;

  static async load(factory) {
    const runtime = new Runtime();
    runtime.#module = await factory();
    runtime.about = JSON.parse(new TextDecoder().decode(runtime.call('describe')));
    const problem = mismatch('the module', runtime.about);
    if (problem) throw new PortableError('version_mismatch', problem);
    return runtime;
  }

  /** Runs one command of bf::portable::Session. Returns the answer as UTF-8 in its own buffer. */
  call(command) {
    if (this.#failed) throw new PortableError('module_failed', 'the module stopped after an internal failure; start a new one');
    const m = this.#module;
    try {
      const text = m.stringToNewUTF8(command);
      const at = m._bf_call(text) >>> 0;
      m._free(text);
      return m.HEAPU8.slice(at, at + m._bf_answer_size());
    } catch (cause) {
      this.#failed = true;  // a trap leaves the instance in an unknown state
      throw new PortableError('module_failed', String(cause));
    }
  }

  /** Verifies an archive completely, then places its files under `root`. */
  async unpack(buffer, root) {
    const { header, files } = await readArchive(buffer);
    const problem = mismatch('the archive', header);
    if (problem) throw new PortableError('version_mismatch', problem);
    for (const { path, content } of files) this.write(`${root}/${path}`, content);
    return header;
  }

  write(path, content) {
    const { FS } = this.#module;
    FS.mkdirTree(path.slice(0, path.lastIndexOf('/')) || '/');
    FS.writeFile(path, content);
  }
  read(path) {
    try {
      return this.#module.FS.readFile(path);
    } catch {
      throw new PortableError('io_error', `${path}: no such file`);
    }
  }
  list(directory) {
    return this.#module.FS.readdir(directory).filter((name) => name !== '.' && name !== '..').sort();
  }
}

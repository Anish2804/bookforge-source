// Answers the same lines as bf_portable, from the WebAssembly module. "+FILE" copies a file in from
// the current directory; "#DIR" lists the SHA-256 of each file in a directory of the module.
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { createInterface } from 'node:readline';
import { pathToFileURL } from 'node:url';

const base = pathToFileURL(`${process.argv[2]}/`);
const { Runtime } = await import(new URL('runtime.mjs', base));
const { default: createModule } = await import(new URL('bookforge.mjs', base));
const runtime = await Runtime.load(createModule);

function answer(line) {
  if (line[0] === '+') {
    runtime.write(`/${line.slice(1)}`, readFileSync(line.slice(1)));
    return '';
  }
  if (line[0] === '#') {
    const directory = line.slice(1);
    return runtime.list(directory).map((name) => `${createHash('sha256').update(runtime.read(`${directory}/${name}`)).digest('hex')} ${name}\n`).join('');
  }
  return runtime.call(line);
}

for await (const line of createInterface({ input: process.stdin })) {
  const text = Buffer.from(answer(line));
  process.stdout.write(text);
  process.stdout.write(text.length > 0 && text.at(-1) === 10 ? '.\n' : '\n.\n');
}

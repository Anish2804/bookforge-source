// bf.archive.v1: "BFARCH01", u32 header length (little endian), SHA-256 of the header, header JSON,
// then the files back to back in header order. tools/bflib/portable.py writes it.
export const ARCHIVE_FORMAT = 'bf.archive.v1';
const PREFIX = 44;
const MAX_HEADER = 1 << 20;
const MAX_FILES = 1024;
const PATH = /^[A-Za-z0-9_-][A-Za-z0-9._-]*(\/[A-Za-z0-9_-][A-Za-z0-9._-]*)*$/;

export class PortableError extends Error {
  constructor(code, message) {
    super(message);
    this.code = code;
  }
}

const damaged = (message) => new PortableError('damaged_archive', message);

async function sha256(bytes) {
  return Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', bytes)), (b) => b.toString(16).padStart(2, '0')).join('');
}

/** Checks every byte before returning any. Files are views into `buffer`. */
export async function readArchive(buffer) {
  const all = new Uint8Array(buffer);
  if (all.length < PREFIX || new TextDecoder().decode(all.subarray(0, 8)) !== 'BFARCH01') throw damaged('this is not a BookForge archive');
  const length = new DataView(buffer).getUint32(8, true);
  if (length > MAX_HEADER || PREFIX + length > all.length) throw damaged('the header is cut short');
  const headerBytes = all.subarray(PREFIX, PREFIX + length);
  const declared = Array.from(all.subarray(12, PREFIX), (b) => b.toString(16).padStart(2, '0')).join('');
  if (await sha256(headerBytes) !== declared) throw damaged('the header does not match its checksum');

  const header = JSON.parse(new TextDecoder().decode(headerBytes));
  if (header.format !== ARCHIVE_FORMAT) throw new PortableError('version_mismatch', `the archive format is ${header.format}, this page reads ${ARCHIVE_FORMAT}`);
  if (!Array.isArray(header.files) || header.files.length > MAX_FILES) throw damaged('the file table is not usable');

  const files = [];
  const seen = new Set();
  let at = PREFIX + length;
  for (const { path, bytes, sha256: expected } of header.files) {
    if (typeof path !== 'string' || !PATH.test(path) || seen.has(path)) throw damaged('a file has an unusable name');
    if (!Number.isSafeInteger(bytes) || bytes < 0 || bytes > all.length - at) throw damaged(`${path} is cut short`);
    const content = all.subarray(at, at + bytes);
    if (await sha256(content) !== expected) throw damaged(`${path} does not match its checksum`);
    seen.add(path);
    files.push({ path, content });
    at += bytes;
  }
  if (at !== all.length) throw damaged('there are bytes after the last file');
  return { header, files };
}

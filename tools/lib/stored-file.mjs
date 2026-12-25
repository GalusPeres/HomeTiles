// src/tiles/config/stored_file.h for host harnesses that bring their own
// String, File and storageFS(). tools/tests/tiles/test-stored-file.mjs runs the
// panel's own reader.
import {readRepoFile} from './admin-source.mjs';

const text = readRepoFile('src/tiles/config/stored_file.h').replace(/\r\n?/g, '\n');
const helper = text.indexOf('// The whole text of a small file.');
if (helper < 0) throw new Error('stored_file.h: readTextFile is gone');

// The header without its includes.
export const storedFileSource = text.replace(/^#(include|pragma).*\n/gm, '');

// StoredFile over the harness's File, as the Linux and PC builds use it.
export const storedFileOverFs = '#define DEVICE_LINUX 1\n' +
  text.slice(0, helper).replace(/^#(include|pragma).*\n/gm, '') + '#undef DEVICE_LINUX\n';

// readTextFile over the harness's File: one open per file.
export const readTextFileOverFs = `
static bool readTextFile(const String& path, size_t least, size_t most, String& out) {
  File file = storageFS().open(path, FILE_READ);
  if (!file) return false;
  const String text = file.readString();
  if (text.size() < least || text.size() > most) return false;
  out = text;
  return true;
}
`;

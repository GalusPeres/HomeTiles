// The tiles' stored files are read through the file system's own calls: one
// search per file instead of the four of Arduino's File (log 2026-12-23: 21 ms
// for a small file on the V2, 33 ms on the S3, 55 of them after the start). The
// panel's own reader runs here over a file system that counts, reads in short
// pieces, breaks off and must get every descriptor back.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';
import {storedFileSource} from '../../lib/stored-file.mjs';

const config = readRepoFile('src/tiles/config/tile_config.cpp').replace(/\r\n?/g, '\n');
assert.equal(config.split('.readString()').length - 1, 2, 'only the two files from before the folders were numbered');
assert.match(config, /StoredFile f\(filePath\);/);
assert.match(config, /StoredFile file\(tileGridFile\(folder_id\)\);/);

// Every board mounts LittleFS where the reader looks.
const devices = path.join(repoRoot, 'src/devices');
for (const name of fs.readdirSync(devices, {recursive: true}).filter(f => f.endsWith('.cpp'))) {
  const source = fs.readFileSync(path.join(devices, name), 'utf8');
  for (const call of source.matchAll(/LittleFS\.begin\(([^)]*)\)/g)) assert.match(call[1], /^\s*true,\s*"\/littlefs"/, name);
}

const out = compileAndRun({
  label: 'Stored files',
  harness: String.raw`
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
bool no_memory = false;
struct String {
  std::string text;
  String() = default;
  String(const char* s) : text(s) {}
  String operator+(const String& other) const { String out; out.text = text + other.text; return out; }
  const char* c_str() const { return text.c_str(); }
  bool reserve(size_t) { return !no_memory; }
  bool concat(const char* s, size_t n) { text.append(s, n); return true; }
};
namespace host {
std::map<std::string, std::string> files;
struct Open { std::string name; size_t at; };
std::map<int, Open> open_files;
int searches = 0, next = 3, largest = 0;
size_t piece = 1 << 20, breaks_at = static_cast<size_t>(-1);
bool seek_fails = false;
}
// Names of their own: a C library may bring the real ones along.
using host_ssize_t = std::ptrdiff_t;
using host_off_t = long long;
#define ssize_t host_ssize_t
#define off_t host_off_t
#define open host_open
#define close host_close
#define lseek host_lseek
#define read host_read
#undef O_RDONLY
#define O_RDONLY 0
int open(const char* name, int mode) {
  ++host::searches;
  assert(mode == 0);
  if (!host::files.count(name)) return -1;
  host::open_files[host::next] = {name, 0};
  return host::next++;
}
int close(int fd) { assert(host::open_files.erase(fd) == 1); return 0; }
off_t lseek(int fd, off_t to, int whence) {
  if (host::seek_fails) return -1;
  auto& f = host::open_files.at(fd);
  f.at = whence == SEEK_END ? host::files[f.name].size() + to : to;
  return f.at;
}
ssize_t read(int fd, void* out, size_t bytes) {
  auto& f = host::open_files.at(fd);
  const std::string& text = host::files[f.name];
  host::largest = std::max<int>(host::largest, bytes);
  if (f.at >= host::breaks_at) return -1;
  bytes = std::min({bytes, text.size() - f.at, host::piece});
  memcpy(out, text.data() + f.at, bytes);
  f.at += bytes;
  return bytes;
}
` + storedFileSource + String.raw`
int main() {
  using namespace host;
  std::string big;
  for (int i = 0; i < 15424; ++i) big += static_cast<char>(i * 7);
  files["/littlefs/_tile_grids/f00003_v7.bin"] = big;
  files["/littlefs/_tile_titles/f3_02.txt"] = std::string("A title\0with", 12) + std::string(300, 'x');
  files["/littlefs/empty"] = "";

  // A page: whole, in small steps, however the file system hands it out.
  for (size_t p : {size_t(1) << 20, size_t(1000), size_t(7)}) {
    piece = p;
    searches = 0;
    StoredFile file("/_tile_grids/f00003_v7.bin");
    std::string got(big.size() + 10, '\0');
    assert(file && file.size() == big.size());
    assert(file.read(&got[0], got.size()) == big.size() && got.compare(0, big.size(), big) == 0);
    assert(searches == 1 && largest <= 1024);
  }
  // In pieces, as the comparison before a save reads it.
  {
    StoredFile file("/_tile_grids/f00003_v7.bin");
    char part[100];
    for (size_t at = 0; at + 100 <= big.size(); at += 100) assert(file.read(part, 100) == 100 && !memcmp(part, &big[at], 100));
  }
  assert(open_files.empty());

  // A text: whole with everything in it, or not at all.
  String text("before");
  searches = 0;
  assert(readTextFile("/_tile_titles/f3_02.txt", 1, 400, text) && text.text == files["/littlefs/_tile_titles/f3_02.txt"]);
  assert(searches == 1);
  text = String("before");
  assert(!readTextFile("/_tile_titles/f3_03.txt", 1, 400, text));
  assert(!readTextFile("/_tile_titles/f3_02.txt", 313, 400, text) && !readTextFile("/_tile_titles/f3_02.txt", 1, 311, text));
  assert(readTextFile("/_tile_titles/f3_02.txt", 312, 312, text));
  text = String("before");
  assert(!readTextFile("/empty", 1, 400, text));
  breaks_at = 128;
  assert(!readTextFile("/_tile_titles/f3_02.txt", 1, 400, text));
  breaks_at = static_cast<size_t>(-1);
  no_memory = true;
  assert(!readTextFile("/_tile_titles/f3_02.txt", 1, 400, text));
  no_memory = false;
  seek_fails = true;
  assert(!readTextFile("/_tile_titles/f3_02.txt", 1, 400, text));
  assert(text.text == "before" && open_files.empty());
  std::cout << "ok\n";
}
`,
});
if (out !== null) {
  assert.equal(out.trim(), 'ok');
  console.log('Stored files: one search each, whole or not at all, every descriptor closed');
}

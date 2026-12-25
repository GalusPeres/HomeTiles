// The camera stream's transport steps (src/video/camera_transport.*) and the
// times its log names (src/video/stream_meter.h), run on the host.
//
// b61: the P4 asks for four 32 KB chunks in flight. With two, a full-screen
// frame of more than 64 KB waited in its middle for an acknowledgement to
// reach Home Assistant's event loop, 20 to 22 pictures a second instead of 30.
// A stream that fails takes the next slower transport, not at once the slowest.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replaceAll('\r\n', '\n');

// No more in flight than every released Bridge since v0.9.8 allows, and no
// chunk the camera task refuses.
const transport = read('src/video/camera_transport.cpp');
const steps = [...transport.matchAll(/\{(\d+) \* 1024, (\d+), (true|false)\},/g)].map(m => [Number(m[1]), Number(m[2]), m[3] === 'true']);
assert.deepEqual(steps, [[32, 4, true], [32, 2, true], [8, 1, false]]);
assert.match(transport, /#if defined\(CONFIG_IDF_TARGET_ESP32P4\)\n    \{32 \* 1024, 4, true\},\n#endif/,
  'the S3 and S31 keep two: their TCP window holds 5.7 KB');
const bridgeStream = path.join(root, '../HomeTiles_Bridge/custom_components/tab5_lvgl/camera_stream.py');
if (fs.existsSync(bridgeStream)) {
  const bridge = fs.readFileSync(bridgeStream, 'utf8');
  assert.equal(Number(bridge.match(/CAMERA_STREAM_MAX_WINDOW(?:: Final)? = (\d+)/)[1]), 4);
}

// Every read of the camera task is timed, the waits for the next frame too.
const stream = read('src/video/camera_stream.cpp');
assert.match(stream, /receive_data\(header, sizeof\(header\), false\);/);
assert.match(stream, /receive_data\(input \+ received_bytes, receive_now, true\);/);
assert.match(stream, /meter\.read\(inside_frame, first_us - started_us, micros\(\) - started_us\);/);
assert.match(read('src/video/tcp_ack_socket.cpp'), /if \(first_bytes_us && received_bytes == 0\) \*first_bytes_us = micros\(\);\s*received_bytes \+=/);

function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (!check.error && check.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: no C++ compiler for the transport steps');
  process.exit(0);
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-camera-transport-'));
try {
  fs.mkdirSync(path.join(work, 'src/video'), {recursive: true});
  fs.mkdirSync(path.join(work, 'src/core/firmware'), {recursive: true});
  for (const file of ['camera_transport.cpp', 'camera_transport.h', 'stream_meter.h']) {
    fs.copyFileSync(path.join(root, 'src/video', file), path.join(work, 'src/video', file));
  }
  fs.writeFileSync(path.join(work, 'src/core/firmware/firmware_version.h'),
    '#pragma once\nextern const char* g_fw_version;\n#define FW_VERSION g_fw_version\n');
  fs.writeFileSync(path.join(work, 'Arduino.h'), `#pragma once
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string>
struct String : std::string {
  String(const char* text = "") : std::string(text) {}
};
struct SerialStub {
  void printf(const char* format, ...) { va_list args; va_start(args, format); (void)format; va_end(args); }
};
extern SerialStub Serial;
`);
  fs.writeFileSync(path.join(work, 'Preferences.h'), `#pragma once
#include <map>
#include "Arduino.h"
extern std::map<std::string, int> g_numbers;
extern std::map<std::string, std::string> g_texts;
struct Preferences {
  bool begin(const char*, bool) { return true; }
  void end() {}
  uint8_t getUChar(const char* key, uint8_t missing) { return g_numbers.count(key) ? static_cast<uint8_t>(g_numbers[key]) : missing; }
  void putUChar(const char* key, uint8_t value) { g_numbers[key] = value; }
  String getString(const char* key, const char* missing) { return String(g_texts.count(key) ? g_texts[key].c_str() : missing); }
  void putString(const char* key, const char* value) { g_texts[key] = value; }
};
`);
  // One process is one boot: the stored values pass through a file.
  fs.writeFileSync(path.join(work, 'main.cpp'), `
#include <fstream>
#include <iostream>
#include "Preferences.h"
#include "src/video/camera_transport.h"
#include "src/video/stream_meter.h"
SerialStub Serial;
std::map<std::string, int> g_numbers;
std::map<std::string, std::string> g_texts;
const char* g_fw_version = "";
static void show() {
  const camera_transport::Request r = camera_transport::request();
  std::cout << r.chunk_bytes / 1024 << "x" << int(r.window) << (r.fast ? "f" : "s") << " ";
}
int main(int argc, char** argv) {
  g_fw_version = argv[2];
  { std::ifstream in(argv[1]); std::string kind, key, value;
    while (in >> kind >> key >> value) { if (kind == "n") g_numbers[key] = std::stoi(value); else g_texts[key] = value; } }
  for (int i = 3; i < argc; ++i) {
    const std::string step = argv[i];
    if (step == "show") show();
    if (step == "start") camera_transport::stream_started(camera_transport::request().fast);
    if (step == "close") camera_transport::popup_closed();
    if (step == "fail") camera_transport::fall_back("test");
    if (step == "restart") camera_transport::planned_restart();
    if (step == "meter") {
      camera_sync::StreamMeter meter;
      for (int frame = 0; frame < 2; ++frame) {
        meter.read(false, 4000, 4100);
        meter.read(true, 0, 9000);
        meter.read(true, 7000, 12000);
        meter.waitedBefore(1000);
        meter.frame();
      }
      const auto part = meter.perFrame(80000);
      std::cout << part.before_ms << "/" << part.inside_ms << "/" << part.reading_ms << "/" << part.own_ms;
      meter.clear();
      const auto none = meter.perFrame(5000);
      std::cout << " " << none.before_ms << "/" << none.own_ms;
    }
  }
  std::ofstream out(argv[1]);
  for (const auto& n : g_numbers) out << "n " << n.first << " " << n.second << "\\n";
  for (const auto& t : g_texts) out << "t " << t.first << " " << t.second << "\\n";
}
`);
  const build = (name, defines) => {
    const program = path.join(work, name + (process.platform === 'win32' ? '.exe' : ''));
    const compiled = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', work, ...defines,
      path.join(work, 'main.cpp'), path.join(work, 'src/video/camera_transport.cpp'), '-o', program], {encoding: 'utf8'});
    assert.equal(compiled.status, 0, compiled.stderr || String(compiled.error));
    return program;
  };
  const panel = (program) => {
    const store = path.join(work, `${path.basename(program)}-${Math.random()}.txt`);
    fs.writeFileSync(store, '');
    return (version, ...stepsToRun) => {
      const run = spawnSync(program, [store, version, ...stepsToRun], {encoding: 'utf8'});
      assert.equal(run.status, 0, run.stderr);
      return run.stdout.trim();
    };
  };

  const p4 = build('p4', ['-DCONFIG_IDF_TARGET_ESP32P4=1']);
  let boot = panel(p4);
  assert.equal(boot('b61', 'show', 'start', 'close'), '32x4f');
  assert.equal(boot('b61', 'show'), '32x4f', 'a stream that ended well leaves nothing behind');
  // Errors: one step each, until the restart.
  assert.equal(boot('b61', 'start', 'fail', 'show', 'start', 'fail', 'show', 'fail', 'show', 'close'), '32x2f 8x1s 8x1s');
  assert.equal(boot('b61', 'show'), '32x4f', 'the next start tries the fastest again');
  // A crash during a stream: one step slower, kept for this firmware only.
  boot('b61', 'start');
  assert.equal(boot('b61', 'show', 'start', 'close'), '32x2f');
  assert.equal(boot('b61', 'show'), '32x2f');
  boot('b61', 'start');
  assert.equal(boot('b61', 'show', 'start'), '8x1s', 'the next crash: the safe one');
  assert.equal(boot('b61', 'show'), '8x1s', 'the safe one marks nothing');
  assert.equal(boot('b62', 'show'), '32x4f', 'a new firmware starts at the top');
  // A crash after an error in the same boot names the step that ran then.
  boot = panel(p4);
  boot('b61', 'start', 'fail', 'start');
  assert.equal(boot('b61', 'show'), '8x1s');
  // A restart the user or an update asked for is no crash.
  boot = panel(p4);
  boot('b61', 'start', 'restart');
  assert.equal(boot('b61', 'show'), '32x4f');
  // The mark of another firmware (b62 crashed, b63 was installed before the
  // next stream and went slow for it) or of one before b64, which did not say
  // whose it was: none of this one's, and gone for good.
  boot = panel(p4);
  boot('b62', 'start');
  assert.equal(boot('b63', 'show'), '32x4f');
  assert.equal(boot('b62', 'show'), '32x4f');
  boot = panel(p4);
  const old = path.join(work, 'old.txt');
  fs.writeFileSync(old, 'n fast_run 1\n');
  assert.equal(spawnSync(p4, [old, 'b64', 'show'], {encoding: 'utf8'}).stdout.trim(), '32x4f');
  // Its own next crash counts as ever.
  spawnSync(p4, [old, 'b64', 'start'], {encoding: 'utf8'});
  assert.equal(spawnSync(p4, [old, 'b64', 'show'], {encoding: 'utf8'}).stdout.trim(), '32x2f');

  const s3 = panel(build('s3', []));
  assert.equal(s3('b61', 'show', 'start', 'fail', 'show'), '32x2f 8x1s');

  // Two frames in 80 ms: 5 ms before each, 7 ms inside, 14.1 ms reading.
  assert.equal(boot('b61', 'meter'), '5/7/14.1/13.9 0/5');
} finally {
  fs.rmSync(work, {recursive: true, force: true});
}
console.log('Camera transport: four chunks in flight on the P4, one step slower a failure');

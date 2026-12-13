// 8-inch, 2026-12-13: the built-in camera showed "camera error" in the Web
// Admin and was gone from Home Assistant until a restart. The Error state was
// a dead end: snapshots and streams are refused in it and nothing probed the
// sensor again. The worker now tries the sensor again on its own
// (src/video/local_camera/sensor_retry.h), the mode table gets the probe's
// three attempts, and every way into the Error state writes a log line.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replaceAll('\r\n', '\n');
const source = read('src/video/local_camera/local_camera.cpp');

// The worker wakes for the retry and runs it between the other jobs.
const worker = source.slice(source.indexOf('void workerMain(void*)'), source.indexOf('bool ensureWorker()'));
assert.match(worker, /local_camera_retry::Tracker retry;/);
assert.match(worker,
  /const uint32_t retry_ms = retry\.remainingMs\(\s*g_enabled\.load\(\), currentState\(\) == ServiceState::Error, millis\(\)\);\s*if \(retry_ms != UINT32_MAX && pdMS_TO_TICKS\(retry_ms\) < wait\) \{\s*wait = pdMS_TO_TICKS\(retry_ms\);/,
  'the worker does not sleep past a due retry');
assert.match(worker,
  /if \(!g_capture_busy\.load\(\) &&\s*retry\.remainingMs\(g_enabled\.load\(\), currentState\(\) == ServiceState::Error, millis\(\)\) == 0\) \{[\s\S]*?releaseAll\(\);\s*const bool recovered = ensureSensor\(true\);\s*retry\.retried\(recovered, millis\(\)\);/,
  'a due retry releases the sensor and probes it again');
assert.match(worker, /\[LocalCam\] Error state \(%s\): trying the sensor again, retry %u/);
// "Not found" stays final: only the Error state is retried.
assert.doesNotMatch(worker, /ServiceState::NotFound/);

// The mode table is retried like the probe.
const ensure = source.slice(source.indexOf('bool ensureSensor(bool report_state) {'),
  source.indexOf('bool ensureSensorWindow() {'));
assert.match(ensure,
  /uint8_t mode_attempts = 0;\s*do \{\s*if \(mode_attempts != 0\) vTaskDelay\(pdMS_TO_TICKS\(kProbeRetryDelayMs\)\);\s*err = loadSensorMode\(g_sensor, turned\);\s*\} while \(err != ESP_OK && \+\+mode_attempts < kProbeAttempts\);/);

// Every change into the Error state inside the worker has a log line before it.
for (const match of source.matchAll(/publishWorkerState\(ServiceState::Error, [^)]+\);/g)) {
  const before = source.slice(Math.max(0, match.index - 700), match.index);
  assert.match(before, /Serial\.printf\("\[LocalCam\] /, `log line before ${match[0]}`);
}
const stop = source.slice(source.indexOf('bool stopStreaming() {'), source.indexOf('struct CaptureStats'));
assert.match(stop, /did not enter standby after the stream: state error/);

const compiler = [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean).find((candidate) => {
  const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
  return !check.error && check.status === 0;
});
if (!compiler) {
  console.log('SKIP: local camera retry timing needs a host C++ compiler');
  process.exit(0);
}

const out = path.join(root, 'build/tests/local-camera-error-retry');
fs.mkdirSync(out, {recursive: true});
const program = path.join(out, 'retry.cpp');
fs.writeFileSync(program, String.raw`
#include "src/video/local_camera/sensor_retry.h"
#include <cassert>
#include <cstdio>

using namespace local_camera_retry;

int main() {
  static_assert(delayMs(0) == 5000 && delayMs(1) == 10000 && delayMs(2) == 20000 &&
                delayMs(3) == 40000 && delayMs(4) == 60000 && delayMs(40) == 60000);

  Tracker t;
  // Ready or switched off: nothing to do.
  assert(t.remainingMs(true, false, 1000) == UINT32_MAX);
  assert(t.remainingMs(false, true, 1000) == UINT32_MAX);

  // The error starts the first wait of 5 s.
  assert(t.remainingMs(true, true, 2000) == 5000);
  assert(t.remainingMs(true, true, 6999) == 1);
  assert(t.remainingMs(true, true, 7000) == 0);

  // A failed retry doubles the wait, up to one per minute.
  t.retried(false, 7100);
  assert(t.remainingMs(true, true, 7100) == 10000);
  assert(t.remainingMs(true, true, 17100) == 0);
  t.retried(false, 17200);
  t.retried(false, 17200);
  t.retried(false, 17200);
  t.retried(false, 17200);
  assert(t.remainingMs(true, true, 17200) == 60000);

  // Back to ready: the next error starts at 5 s again.
  t.retried(true, 80000);
  assert(t.remainingMs(true, false, 80000) == UINT32_MAX);
  assert(t.remainingMs(true, true, 90000) == 5000);

  // Switching the camera off ends the wait; millis() wrapping is harmless.
  assert(t.remainingMs(false, true, 91000) == UINT32_MAX);
  assert(t.remainingMs(true, true, 0xFFFFF000u) == 5000);
  assert(t.remainingMs(true, true, 0x00000388u) == 0);
  std::puts("ok");
  return 0;
}
`);
const exe = path.join(out, `retry${process.platform === 'win32' ? '.exe' : ''}`);
const build = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-I', root, program, '-o', exe],
  {encoding: 'utf8'});
assert.equal(build.status, 0, build.stderr || build.stdout);
const run = spawnSync(exe, [], {encoding: 'utf8'});
assert.equal(run.status, 0, run.stderr || run.stdout);

console.log('Local camera: an error is retried by the worker, the mode table gets three attempts: PASS');

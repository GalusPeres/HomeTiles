// A single snapshot gives the camera pipeline back at once (user 2026-12-11,
// V2 b809): Home Assistant's preview on the panel's device page took one
// snapshot, the pipeline then held about 4.5 MB of PSRAM for its 30 s idle
// time, and a screensaver started meanwhile got no composite frame
// ("PSRAM budget too small") and came up in draw bands. A wanted stream keeps
// its pipeline.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';

const source = readRepoFile('src/video/local_camera/local_camera.cpp');
const worker = source.slice(source.indexOf('void workerMain(void*)'));
assert.match(worker,
  /if \(bits & kNotifyCapture\) \{\s*runCapture\(\);[\s\S]*?if \(g_pipe\.ready && !g_stream_wanted\.load\(\)\) releasePipeline\(\);\s*\}\s*if \(\(bits & kNotifyStream\)/,
  'the pipeline is released right after the snapshot, before a stream may start');
// The upload ends inside runCapture, so nothing reads the pipeline's JPEG after it.
const capture = source.slice(source.indexOf('void runCapture() {'), source.indexOf('void workerMain(void*)'));
assert.match(capture, /mqttStreamPublishWait\(kStreamPollMs, false\)/);
assert.match(capture, /g_capture_busy\.store\(false\);\s*\}/);

console.log('Local camera: a single snapshot releases its pipeline at once: PASS');

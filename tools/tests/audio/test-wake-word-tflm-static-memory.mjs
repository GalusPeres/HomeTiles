// 2026-12-14, b831 on arduino-esp32 4.0.0 (Guition V2 and Waveshare 8-inch):
// "[WakeWord] alexa: unexpected input or output tensor", then "[Speaker] Wake
// word disabled: model setup failed"; Home Assistant offered no wake word.
// The TensorFlow Lite Micro library is built with TF_LITE_STATIC_MEMORY, which
// selects the reduced TfLiteTensor (it starts with the quantization data).
// arduino-esp32 3.3.7 passed that define to every file in its SDK flags; 4.0
// ships neither the library nor the define, so wake_word_engine.cpp read the
// tensors with the full layout and found the wrong type.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');

function sources(dir) {
  return fs.readdirSync(path.join(root, dir), {withFileTypes: true}).flatMap((entry) => {
    const relative = `${dir}/${entry.name}`;
    if (entry.isDirectory()) return sources(relative);
    return /\.(c|cc|cpp|h|hpp|ino)$/.test(entry.name) ? [relative] : [];
  });
}

// The library keeps the define it was built with.
assert.match(read('tools/esp-tflite-micro-4.0.0/build-tflm.sh'), /^COMMON="[^"\n]*-DTF_LITE_STATIC_MEMORY\b/m,
  'the TensorFlow Lite Micro library is built with TF_LITE_STATIC_MEMORY');

// Every file that sees a TensorFlow Lite Micro header sets it before its
// first include, so no header in between can pull the full structs in.
const users = [...sources('src'), 'HomeTiles.ino']
  .filter((file) => /^\s*#\s*include\s*[<"]tensorflow\//m.test(read(file)));
assert.ok(users.includes('src/audio/wakeword/wake_word_engine.cpp'), 'the wake word engine uses TensorFlow Lite Micro');
for (const file of users) {
  const text = read(file);
  const define = text.search(/^#ifndef TF_LITE_STATIC_MEMORY\n#define TF_LITE_STATIC_MEMORY\n#endif$/m);
  const firstInclude = text.search(/^\s*#\s*include\b/m);
  assert.ok(define >= 0, `${file} must define TF_LITE_STATIC_MEMORY`);
  assert.ok(define < firstInclude, `${file} must define TF_LITE_STATIC_MEMORY before its first include`);
  // The compiler stops a build whose headers and library disagree.
  assert.match(text, /static_assert\(offsetof\(TfLiteTensor, quantization\) == 0,/,
    `${file} must check the TfLiteTensor layout at compile time`);
}

// The builds do not pass the define as a flag: a changed flag set makes
// arduino-cli discard every warm build cache.
for (const file of ['tools/build-firmware-local.ps1', '.github/workflows/firmware.yml']) {
  assert.doesNotMatch(read(file), /-DTF_LITE_STATIC_MEMORY/, `${file} must not pass TF_LITE_STATIC_MEMORY as a flag`);
}

console.log(`PASS: ${users.length} TensorFlow Lite Micro user(s) share the library's TF_LITE_STATIC_MEMORY layout`);

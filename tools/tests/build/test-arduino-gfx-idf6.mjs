// 2026-12-14, b831 on arduino-esp32 4.0.0: the Waveshare 4B build stopped in
// GFX Library for Arduino 1.6.5 ("esp_lcd_dpi_panel_config_t has no member
// named pixel_format"). Four of the library's bus files do not compile with
// ESP-IDF 6, on ESP32-P4 and ESP32-S3 alike, and every profile that includes
// Arduino_GFX_Library.h compiles all of them. The builds replace those files
// with the versions in tools/arduino-gfx-1.6.5-idf6.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

import {applyGfxIdf6Fix, fixedFiles, fixRoot, gfxVersion} from '../../arduino-gfx-idf6.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');
const fixed = (name) => read(`tools/arduino-gfx-1.6.5-idf6/src/databus/${name}`);

// The sketch profiles and the CI still pin the version the files are for.
assert.match(read('sketch.yaml'), new RegExp(`GFX Library for Arduino \\(${gfxVersion.replaceAll('.', '\\.')}\\)`));
assert.equal(fixedFiles.length, 5);
for (const {file, stockSha256} of fixedFiles) {
  assert.ok(fs.existsSync(path.join(fixRoot, file)), `${file} is missing from tools/arduino-gfx-1.6.5-idf6`);
  assert.match(stockSha256, /^[0-9a-f]{64}$/);
}
assert.ok(fs.existsSync(path.join(fixRoot, 'license.txt')), 'the library license stays with its files');

// Each file takes the ESP-IDF 6 path and keeps the stock one for 3.x.
const dsi = fixed('Arduino_ESP32DSIPanel.cpp');
assert.match(dsi, /#if \(ESP_ARDUINO_VERSION_MAJOR <= 3\)\n\s*\.pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565,\n#else\n[\s\S]*?\.in_color_format = LCD_COLOR_FMT_RGB565,\n\s*\.out_color_format = LCD_COLOR_FMT_RGB565,\n#endif/);
assert.match(dsi, /#if \(ESP_ARDUINO_VERSION_MAJOR <= 3\)\n\s*\.flags = \{\n\s*\.use_dma2d = true,\n\s*\},\n#endif/);
const rgb = fixed('Arduino_ESP32RGBPanel.cpp');
assert.match(rgb, /ESP_ARDUINO_VERSION_MAJOR >= 4\)\n[^\n]*\n\s*\.in_color_format = LCD_COLOR_FMT_RGB565,\n\s*\.num_fbs = 1,\n\s*\.bounce_buffer_size_px = _bounce_buffer_size_px,\n\s*\.dma_burst_size = 64,\n#endif/);
assert.match(rgb, /ESP_ARDUINO_VERSION_MAJOR < 4\)\n\s*\.sram_trans_align = 8,\n\s*\.psram_trans_align = 64,\n#endif/);
assert.equal([...rgb.matchAll(/panel_config\.data_gpio_nums\[\d+\] = \(gpio_num_t\)_[rgb]\d;/g)].length, 32);
assert.doesNotMatch(rgb, /_gpio_nums?(\[\d+\])? = _[a-z]/, 'no RGB pin is assigned without its gpio_num_t cast');
const lcd8 = fixed('Arduino_ESP32LCD8.cpp');
assert.equal([...lcd8.matchAll(/\.dc_gpio_num = \(gpio_num_t\)_dc,\n\s*\.wr_gpio_num = \(gpio_num_t\)_wr,/g)].length, 2);
assert.doesNotMatch(lcd8, /_gpio_nums? = (\{)?_[a-z]/, 'no LCD8 pin is assigned without its gpio_num_t cast');
const spi = fixed('Arduino_ESP32SPI.cpp');
assert.match(spi, /#elif CONFIG_IDF_TARGET_ESP32S3\n#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL\(6, 0, 0\)\n[\s\S]*?spi_ll_enable_bus_clock\(SPI2_HOST, true\);[\s\S]*?#else\n[\s\S]*?periph_ll_reset\(PERIPH_SPI2_MODULE\);/);
assert.match(spi, /#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL\(6, 0, 0\)\n\s*if \(_spi_num == FSPI\)\n\s*\{\n\s*PERIPH_RCC_ACQUIRE_ATOMIC\(PERIPH_GPSPI2_MODULE, ref_count\)/);
assert.match(fixed('Arduino_ESP32SPI.h'), /#include "esp_idf_version\.h"\n#include "esp_private\/periph_ctrl\.h"\n#if !CONFIG_IDF_TARGET_ESP32 && !CONFIG_IDF_TARGET_ESP32S2\n#include "hal\/spi_ll\.h"\n#endif/);

// The apply step: a library that already holds the files stays untouched, a
// foreign file or version stops it before anything is written.
const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-gfx-'));
try {
  const makeLibrary = (name, version) => {
    const library = path.join(temp, name);
    for (const {file} of fixedFiles) {
      fs.mkdirSync(path.dirname(path.join(library, file)), {recursive: true});
      fs.copyFileSync(path.join(fixRoot, file), path.join(library, file));
    }
    fs.writeFileSync(path.join(library, 'library.properties'), `name=GFX Library for Arduino\nversion=${version}\n`);
    return library;
  };
  const done = makeLibrary('done', gfxVersion);
  const before = fixedFiles.map(({file}) => fs.statSync(path.join(done, file)).mtimeMs);
  assert.equal(applyGfxIdf6Fix({library: done}), 0, 'a fixed library needs no change');
  assert.deepEqual(fixedFiles.map(({file}) => fs.statSync(path.join(done, file)).mtimeMs), before,
    'files that hold the fix are not rewritten');

  const foreign = makeLibrary('foreign', gfxVersion);
  const stockLike = path.join(foreign, fixedFiles[0].file);
  const last = path.join(foreign, fixedFiles.at(-1).file);
  fs.writeFileSync(last, '// some other version\n');
  fs.writeFileSync(stockLike, '// not stock either\n');
  assert.throws(() => applyGfxIdf6Fix({library: foreign}), /neither the stock 1\.6\.5 file nor its ESP-IDF 6 version/);
  assert.equal(fs.readFileSync(last, 'utf8'), '// some other version\n', 'nothing is written when a check fails');

  assert.throws(() => applyGfxIdf6Fix({library: makeLibrary('newer', '1.7.0')}), /is GFX Library for Arduino 1\.7\.0/);
  assert.throws(() => applyGfxIdf6Fix({library: path.join(temp, 'missing')}), /was not found/);

  // With the real 1.6.5 at hand (the local sketchbook), the stock hashes hold:
  // a fresh copy takes all five files, a second run changes nothing.
  const sketchbook = path.join(os.homedir(), 'Documents', 'Arduino', 'libraries', 'GFX_Library_for_Arduino');
  let stockChecked = 'no local 1.6.5 to copy from';
  if (fs.existsSync(path.join(sketchbook, 'library.properties')) &&
      fs.readFileSync(path.join(sketchbook, 'library.properties'), 'utf8').includes(`version=${gfxVersion}`)) {
    const copy = path.join(temp, 'copy', 'GFX_Library_for_Arduino');
    assert.equal(applyGfxIdf6Fix({library: copy, from: sketchbook}), fixedFiles.length);
    assert.equal(applyGfxIdf6Fix({library: copy, from: sketchbook}), 0);
    assert.ok(fs.existsSync(path.join(copy, 'src', 'Arduino_GFX_Library.h')), 'the copy holds the whole library source');
    stockChecked = 'stock hashes match the local 1.6.5';
  }

  // Both builds use the fixed files.
  const local = read('tools/build-firmware-local.ps1');
  assert.match(local, /\$gfxLibrary = Join-Path \(\[Environment\]::GetFolderPath\('MyDocuments'\)\) 'Arduino\\gfx-1\.6\.5-idf6\\GFX_Library_for_Arduino'/);
  assert.match(local, /'arduino-gfx-idf6\.mjs'\) `\n\s*--library \$gfxLibrary --from \(Join-Path \$libraries 'GFX_Library_for_Arduino'\)\nif \(\$LASTEXITCODE -ne 0\) \{\n\s*throw /);
  assert.match(local, /'--library', \$gfxLibrary,/);
  const workflow = read('.github/workflows/firmware.yml');
  const apply = workflow.indexOf('run: node tools/arduino-gfx-idf6.mjs --library "$HOME/Arduino/libraries/GFX_Library_for_Arduino"');
  const compile = workflow.indexOf('      - name: Compile firmware');
  assert.ok(apply > 0 && apply < compile, 'the workflow applies the files before it compiles');
  const step = workflow.slice(workflow.lastIndexOf('      - name:', apply), apply);
  assert.match(step, /if: \$\{\{ \(!inputs\.repair_s3_release \|\| matrix\.rx_variant == 'native-s3'\) && \(!inputs\.board \|\| inputs\.board == matrix\.key\) \}\}/,
    'the step runs for exactly the jobs that compile');

  console.log(`PASS: GFX Library for Arduino ${gfxVersion} gets its five ESP-IDF 6 files in both builds (${stockChecked})`);
} finally {
  fs.rmSync(temp, {recursive: true, force: true});
}

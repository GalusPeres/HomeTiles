// A browser that opens the panel's own USB port restarts the chip, and an update
// that was being written is lost with it (Guition V2, 2026-12-26: at 5.2 of
// 6.3 MB, the panel came back with the old firmware). While an update runs the
// chip refuses that, and never longer: the flasher needs the same restart.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';

const guard = readRepoFile('src', 'core', 'firmware', 'usb_restart.cpp');
assert.match(guard, /if \(!on\) return;\n\s*if \(forbidden\) REG_SET_BIT\(USB_SERIAL_JTAG_CHIP_RST_REG, USB_SERIAL_JTAG_USB_UART_CHIP_RST_DIS\);\n\s*else REG_CLR_BIT\(USB_SERIAL_JTAG_CHIP_RST_REG, USB_SERIAL_JTAG_USB_UART_CHIP_RST_DIS\);/,
  'only with the port\'s clock on, and both ways');

const body = (source, head) => {
  const start = source.indexOf(head);
  assert.ok(start >= 0, head);
  return source.slice(start, source.indexOf('\n}\n', start));
};

const web = readRepoFile('src', 'web', 'server', 'handlers', 'web_admin_ota.cpp');
assert.match(body(web, 'void prepareDisplayForOtaInstall() {'), /usb_restart::forbid\(\);/);
assert.match(body(web, 'void restoreDisplayAfterOtaFailure() {'), /usb_restart::allow\(\);/);
assert.equal(web.match(/usb_restart::/g).length, 2, 'the two that belong together');

const github = readRepoFile('src', 'core', 'firmware', 'github_update.cpp');
const held = github.indexOf('const usb_restart::Forbidden no_usb_restart;');
assert.ok(held > 0 && held < github.indexOf('Update.begin(total_sz, U_FLASH)'), 'until the install function returns');

const board = readRepoFile('src', 'core', 'hardware', 'board_hal.cpp');
assert.match(body(board, 'bool BoardHAL::init() {'), /usb_restart::allow\(\);[\s\S]*Device::init\(\)/, 'after an update that ended in a crash');
assert.match(body(board, 'void BoardHAL::restart() {'), /^void BoardHAL::restart\(\) \{\n\s*usb_restart::allow\(\);/, 'the switch lives through a restart');
assert.ok(web.includes('BoardHAL::restart();'), 'the update restarts through it');

assert.match(readRepoFile('src', 'core', 'diagnostics', 'crash_log.cpp'), /case ESP_RST_USB: return "USB port opened";/);
console.log('Opening the USB port cannot end an update, and restarts the panel at any other time');

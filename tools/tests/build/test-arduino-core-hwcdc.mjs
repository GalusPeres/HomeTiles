// The serial driver of arduino-esp32 4.0.0 must not take an interrupt per host
// IN token (30 % of the draw core with a log open, Guition V2 b835/b836).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

import {MARKER, patchHwcdc} from '../../arduino-core-hwcdc.mjs';

const TOKEN = 'USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1';

// The parts of HWCDC.cpp the patch touches, in file order.
const stock = [
  'static void hw_cdc_reset_session(void) {',
  '  last_in_token_us = 0;',
  '  last_tx_taken_us = 0;',
  '}',
  'static void hw_cdc_isr_handler(void *arg) {',
  `  if (usbjtag_intr_status & ${TOKEN}) {`,
  '    last_in_token_us = esp_timer_get_time();',
  `    usb_serial_jtag_ll_clr_intsts_mask(${TOKEN});`,
  '  }',
  '    portENTER_CRITICAL_ISR(&hw_cdc_tx_mux);',
  '    line_event_us = esp_timer_get_time();',
  '    portEXIT_CRITICAL_ISR(&hw_cdc_tx_mux);',
  '  if (usbjtag_intr_status & USB_SERIAL_JTAG_INTR_BUS_RESET) {',
  '    last_in_token_us = 0;',
  '    last_tx_taken_us = 0;',
  '    burst_start_us = 0;',
  '  }',
  '}',
  'bool HWCDC::isCDC_Connected() {',
  '  now = esp_timer_get_time();',
  '  token_us = last_in_token_us;',
  '}',
  'void HWCDC::begin() {',
  '  intr_mask =',
  `    USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY | USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT | USB_SERIAL_JTAG_INTR_BUS_RESET | ${TOKEN};`,
  '  usb_serial_jtag_ll_ena_intr_mask(intr_mask);',
  '}',
  '',
].join('\n');

const patched = patchHwcdc(stock);
assert.ok(patched.includes(MARKER));

// The interrupt is no longer enabled.
const mask = patched.slice(patched.indexOf('intr_mask ='), patched.indexOf('usb_serial_jtag_ll_ena_intr_mask(intr_mask)'));
assert.ok(!mask.includes(TOKEN), 'the IN token interrupt must stay disabled');

// The connection check reads and clears the raw bit before it reads the stamp.
const check = patched.slice(patched.indexOf('bool HWCDC::isCDC_Connected()'), patched.indexOf('void HWCDC::begin()'));
const poll = check.indexOf(`usb_serial_jtag_ll_get_intraw_mask() & ${TOKEN}`);
assert.ok(poll > 0, 'the connection check must poll the raw token bit');
assert.ok(check.indexOf('last_in_token_us = now;') > poll);
assert.ok(check.indexOf('token_us = last_in_token_us;') > check.indexOf('last_in_token_us = now;'));

// A DTR edge and a bus reset drop a token latched before them.
const isr = patched.slice(patched.indexOf('static void hw_cdc_isr_handler'), patched.indexOf('bool HWCDC::isCDC_Connected()'));
assert.equal(isr.split(`usb_serial_jtag_ll_clr_intsts_mask(${TOKEN});`).length - 1, 3);

// Applying it again changes nothing; CRLF files keep their line ends.
assert.equal(patchHwcdc(patched), patched);
const crlf = patchHwcdc(stock.replace(/\n/g, '\r\n'));
assert.equal(crlf.replace(/\r\n/g, '\n'), patched);
assert.ok(!/[^\r]\n/.test(crlf));

// Another core version is refused instead of half patched.
assert.throws(() => patchHwcdc(stock.replace('token_us = last_in_token_us;', 'token_us = 0;')), /not found exactly once/);

// The installed core, when present, takes the patch (or already carries it).
const core = path.join(os.homedir(), 'Documents', 'Arduino', 'esp32-core-4.0.0', 'packages', 'esp32', 'hardware', 'esp32', '4.0.0', 'cores', 'esp32', 'HWCDC.cpp');
if (fs.existsSync(core)) {
  const backup = `${core}.hometiles-stock-backup`;
  const installed = fs.readFileSync(fs.existsSync(backup) ? backup : core, 'utf8');
  assert.ok(patchHwcdc(installed).includes(MARKER));
  console.log('arduino core HWCDC patch: installed core checked');
}
console.log('arduino core HWCDC patch tests passed');

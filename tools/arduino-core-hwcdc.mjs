#!/usr/bin/env node
// arduino-esp32 4.0.0 learns whether the serial monitor is open from the IN
// tokens the host sends to the USB Serial/JTAG endpoint, and takes one
// interrupt per token. A host with the COM port open polls about 100,000 times
// a second: measured on the Guition V2 (b835/b836), 2,870 interrupts in 30 ms
// took 28-30 % of the draw core, and every frame was 1.5 times slower while a
// log was being read. 3.3.7 has no such interrupt.
//
// The token bit also latches in the raw interrupt register while its interrupt
// is off. This tool turns the interrupt off and lets the connection check read
// and clear that raw bit instead: same decision, no interrupt load.
//
// Usage: node tools/arduino-core-hwcdc.mjs --core <.../hardware/esp32/4.0.0> [--check]
// Identical files are left untouched, so core objects in warm caches stay valid.
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

export const MARKER = '// HomeTiles: IN tokens are polled, not taken as interrupts (tools/arduino-core-hwcdc.mjs).';

const TOKEN = 'USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1';
const CLEAR = `usb_serial_jtag_ll_clr_intsts_mask(${TOKEN});`;

// [what, text to find exactly once, replacement]
const EDITS = [
  [
    'interrupt enable mask',
    `USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY | USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT | USB_SERIAL_JTAG_INTR_BUS_RESET | ${TOKEN};`,
    `USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY | USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT | USB_SERIAL_JTAG_INTR_BUS_RESET;\n  ${MARKER}`,
  ],
  [
    'DTR edge drops earlier tokens',
    '    portENTER_CRITICAL_ISR(&hw_cdc_tx_mux);\n    line_event_us = esp_timer_get_time();\n    portEXIT_CRITICAL_ISR(&hw_cdc_tx_mux);\n',
    '    portENTER_CRITICAL_ISR(&hw_cdc_tx_mux);\n    line_event_us = esp_timer_get_time();\n    portEXIT_CRITICAL_ISR(&hw_cdc_tx_mux);\n' +
      `    // A token latched before this edge must not count as one after it.\n    ${CLEAR}\n`,
  ],
  [
    'bus reset drops earlier tokens',
    '    last_in_token_us = 0;\n    last_tx_taken_us = 0;\n    burst_start_us = 0;\n',
    `    ${CLEAR}\n    last_in_token_us = 0;\n    last_tx_taken_us = 0;\n    burst_start_us = 0;\n`,
  ],
  [
    'connection check polls the raw token bit',
    '  now = esp_timer_get_time();\n  token_us = last_in_token_us;\n',
    '  now = esp_timer_get_time();\n' +
      `  if (usb_serial_jtag_ll_get_intraw_mask() & ${TOKEN}) {\n` +
      '    // The host polled since the last check: the COM port is open.\n' +
      `    ${CLEAR}\n    last_in_token_us = now;\n  }\n` +
      '  token_us = last_in_token_us;\n',
  ],
];

// Returns the patched source; throws when the core file is not the one this
// patch was written for.
export function patchHwcdc(source) {
  if (source.includes(MARKER)) return source;
  const eol = source.includes('\r\n') ? '\r\n' : '\n';
  let text = source.replace(/\r\n/g, '\n');
  for (const [what, find, replacement] of EDITS) {
    const first = text.indexOf(find);
    if (first < 0 || text.indexOf(find, first + 1) >= 0) {
      throw new Error(`HWCDC.cpp: "${what}" not found exactly once; this core version needs a new look.`);
    }
    text = text.slice(0, first) + replacement + text.slice(first + find.length);
  }
  return eol === '\n' ? text : text.replace(/\n/g, eol);
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const argv = process.argv.slice(2);
  const at = argv.indexOf('--core');
  if (at < 0 || !argv[at + 1]) {
    console.error('Usage: node tools/arduino-core-hwcdc.mjs --core <core directory> [--check]');
    process.exit(2);
  }
  const file = path.join(argv[at + 1], 'cores', 'esp32', 'HWCDC.cpp');
  const source = fs.readFileSync(file, 'utf8');
  const patched = patchHwcdc(source);
  if (patched === source) {
    console.log(`HWCDC.cpp: IN token polling already in place (${file})`);
  } else if (argv.includes('--check')) {
    console.error(`HWCDC.cpp is not patched: ${file}`);
    process.exit(1);
  } else {
    const backup = `${file}.hometiles-stock-backup`;
    if (!fs.existsSync(backup)) fs.copyFileSync(file, backup);
    fs.writeFileSync(file, patched);
    console.log(`HWCDC.cpp: IN token polling applied (${file})`);
  }
}

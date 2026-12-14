// Issue #181 (JC1060P470C V3, C6 firmware 3.1.0): the co-processor pads every
// frame of a read to a 4-byte boundary. ESP-Hosted 2.11.6 reads the frames
// back to back, landed one to three bytes early and dropped the rest of the
// read ("len[1]>max[1524] OR offset[521] != exp[12], Drop"). ESP-Hosted 2.13.1
// of arduino-esp32 4.0.0 still does; the release SDIO object steps over that
// padding (tools/esp-hosted-4.0.0-fixes/hometiles-rx-rpc-2.13.1.patch).
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const fixDir = 'tools/esp-hosted-4.0.0-fixes';
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');
const bytes = (relativePath) => fs.readFileSync(path.join(root, relativePath));
const sha256 = (relativePath) =>
  crypto.createHash('sha256').update(bytes(relativePath)).digest('hex');

const marker = 'HomeTiles SDIO RX follows 4-byte frame padding (co-processor firmware 3.x)';
const patch = read(`${fixDir}/hometiles-rx-rpc-2.13.1.patch`);
const readme = read(`${fixDir}/README.md`);

// The new log line is rate-limited; the marker is printed once at start.
const added = patch.split('\n').filter((line) => line.startsWith('+') && !line.startsWith('+++'));
assert.equal(added.filter((line) => line.includes('"HomeTiles SDIO RX frame padding skipped: "')).length, 2, 'tail + padding');
assert.equal(added.filter((line) => line.includes('"HomeTiles SDIO RX follows 4-byte frame padding "')).length, 1, 'marker');
assert.ok(added.some((line) => line.includes('sdio_diag_pad_skips = 0;')), 'counter resets with the bus');

// Both release objects carry the marker and keep the earlier backports.
for (const variant of ['esp32p4-libs', 'esp32p4_es-libs']) {
  const object = `${fixDir}/${variant}/sdio_drv.c.obj`;
  const data = bytes(object);
  assert.ok(data.includes(Buffer.from(marker)), `${object} follows the frame padding`);
  assert.ok(
    data.includes(Buffer.from(
      'HomeTiles SDIO RX parks reads for the drain task and skips empty windows (ESP-Hosted 3.x)')),
    `${object} keeps the 3.x RX rules`,
  );
  assert.ok(readme.includes(sha256(object)), `README lists the SHA-256 of ${object}`);
}
// Hash the patch text with LF endings: a Windows checkout may rewrite it.
assert.ok(readme.includes(crypto.createHash('sha256').update(patch).digest('hex')));

// The release workflow and the local build refuse a P4 image without it.
assert.ok(read('.github/workflows/firmware.yml')
  .includes(`grep -a -F -q "${marker}" "\${firmware_bin}"`));
const localBuild = read('tools/build-firmware-local.ps1');
assert.ok(localBuild.includes(`Select-String -SimpleMatch '${marker}'`));
assert.match(localBuild, /\$resolvedEspHostedRxVariant -ne 'repo-short-tail' -and\s+-not \$sdioRxFramePaddingMarker/);

// Run the patch's own code on the host: the two helpers and the block at the
// top of the stream loop come straight from the patch's added lines.
const cut = (from, to) => {
  const lines = patch.split('\n');
  const start = lines.findIndex((line) => line.startsWith(from));
  const end = lines.findIndex((line, index) => index > start && line.startsWith(to));
  assert.ok(start >= 0 && end > start, `patch holds the block from "${from}"`);
  const block = lines.slice(start, end);
  assert.ok(block.every((line) => line.startsWith('+')), 'the block is new code only');
  return block.map((line) => line.slice(1)).join('\n');
};
const helpers = cut('+/* True when the bytes at buf can start a frame', ' // extract packets');
const loopTop = cut('+\t\t/* Fewer bytes than a header cannot be a frame', ' \t\tif (!is_valid_sdio_rx_packet');

const compiler = [process.env.CC, 'clang', 'gcc', 'cc'].filter(Boolean)
  .find((candidate) => {
    const result = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    return !result.error && result.status === 0;
  });
if (!compiler) {
  console.log('SKIP: ESP-Hosted RX frame padding walk needs a host C compiler');
  process.exit(0);
}

const out = path.join(root, 'build/tests/esp-hosted-rx-frame-padding');
fs.mkdirSync(out, {recursive: true});
const harness = path.join(out, 'walk.c');
fs.writeFileSync(harness, `
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct esp_payload_header { uint8_t bytes[12]; };
#define MAX_PAYLOAD_SIZE 1524
#define ESP_OK 0
#define ESP_FAIL -1
#define TAG ""
#define ESP_LOGE(...) ((void)0)
typedef int esp_err_t;

static uint32_t sdio_diag_pad_skips;
static bool sdio_diag_should_log(uint32_t count) { return count == 0; }

${helpers}

static int frames;
static uint32_t lens[16];

/* The 2.11.6 stream loop with the patch's block at its top. */
static esp_err_t walk(uint8_t *buf, uint32_t buf_len)
{
	do {
#ifndef WITHOUT_FIX
${loopTop}
#endif
		uint32_t len = buf[2] | ((uint32_t)buf[3] << 8);
		uint32_t offset = buf[4] | ((uint32_t)buf[5] << 8);

		if (!len || len > MAX_PAYLOAD_SIZE || offset != 12) {
			if (!(buf[2] | buf[3] | buf[4] | buf[5]))
				return ESP_OK; /* empty window */
			return ESP_FAIL;   /* the rest of the read is dropped */
		}
		if (len + offset > buf_len)
			return ESP_FAIL;
		lens[frames++] = len;
		buf     += len + offset;
		buf_len -= len + offset;
	} while (buf_len);
	return ESP_OK;
}

static uint8_t stream[8192];
static uint32_t used;

static void frame(uint8_t if_type, uint32_t len)
{
	uint8_t *h = stream + used;
	memset(h, 0xA5, 12 + len);
	h[0] = if_type; h[1] = 0;
	h[2] = len & 0xff; h[3] = len >> 8;
	h[4] = 12; h[5] = 0;
	used += 12 + len;
}
static void fill(uint8_t value, uint32_t count)
{
	memset(stream + used, value, count);
	used += count;
}
static void report(const char *name)
{
	/* Bytes behind the read are stale data of an earlier read. */
	memset(stream + used, 0x5A, 16);
	frames = 0;
	sdio_diag_pad_skips = 0;
	int result = walk(stream, used);
	printf("%s %d %d %" PRIu32, name, result, frames, sdio_diag_pad_skips);
	for (int i = 0; i < frames; i++) printf(" %" PRIu32, lens[i]);
	printf("\\n");
	used = 0;
}

int main(void)
{
	/* #181 log at 25.3 s: two padding bytes, then len 521, remaining 538. */
	frame(1, 42); fill(0, 2); frame(1, 521); fill(0, 3); report("two_pad");
	/* #181 log at 56.8 s: one padding byte, then len 446. */
	frame(0, 443); fill(0, 1); frame(0, 446); fill(0, 2); report("one_pad");
	/* Three padding bytes before a station frame whose length ends in 00:
	 * read early this looks like an empty window. */
	frame(0, 5); fill(0, 3); frame(0, 512); report("three_pad");
	/* C6 firmware 2.3.2: frames back to back on any address, no padding. */
	frame(1, 41); frame(0, 7); frame(1, 100); report("back_to_back");
	/* One or two bytes left behind the last frame, stale bytes after them. */
	frame(1, 42); fill(0, 2); report("tail");
	/* An empty read window stays an empty window. */
	fill(0, 64); report("empty_window");
	/* Undecodable data is still dropped, also behind a nonzero byte. */
	frame(1, 40); fill(0x77, 40); report("garbage");
	frame(1, 41); fill(0x77, 1); fill(0, 2); frame(1, 60); report("nonzero_gap");
	return 0;
}
`);

const run = (defines) => {
  const exe = path.join(out, `walk${defines.length ? '-old' : ''}${process.platform === 'win32' ? '.exe' : ''}`);
  const build = spawnSync(compiler, ['-std=c11', '-O1', '-Wall', '-Wextra', ...defines, harness, '-o', exe],
    {encoding: 'utf8'});
  assert.equal(build.status, 0, build.stderr || build.stdout);
  const result = spawnSync(exe, [], {encoding: 'utf8'});
  assert.equal(result.status, 0, result.stderr);
  return Object.fromEntries(result.stdout.trim().split(/\r?\n/).map((line) => {
    const [name, status, frames, skips, ...lens] = line.split(' ');
    return [name, {ok: status === '0', frames: Number(frames), skips: Number(skips), lens: lens.map(Number)}];
  }));
};

const fixed = run([]);
assert.deepEqual(fixed.two_pad, {ok: true, frames: 2, skips: 2, lens: [42, 521]});
assert.deepEqual(fixed.one_pad, {ok: true, frames: 2, skips: 2, lens: [443, 446]});
assert.deepEqual(fixed.three_pad, {ok: true, frames: 2, skips: 1, lens: [5, 512]});
assert.deepEqual(fixed.back_to_back, {ok: true, frames: 3, skips: 0, lens: [41, 7, 100]},
  'firmware 2.3.2 never takes the new path');
assert.deepEqual(fixed.tail, {ok: true, frames: 1, skips: 1, lens: [42]});
assert.deepEqual(fixed.empty_window, {ok: true, frames: 0, skips: 0, lens: []});
assert.equal(fixed.garbage.ok, false);
assert.equal(fixed.nonzero_gap.ok, false);
assert.equal(fixed.nonzero_gap.frames, 1);

// Without the block the frames behind the padding are lost, as in the field log.
const old = run(['-DWITHOUT_FIX']);
assert.equal(old.two_pad.ok, false);
assert.equal(old.two_pad.frames, 1);
assert.equal(old.one_pad.frames, 1);
assert.deepEqual(old.three_pad, {ok: true, frames: 1, skips: 0, lens: [5]}, 'lost without a log line');
assert.deepEqual(old.back_to_back, fixed.back_to_back);

console.log('ESP-Hosted RX: frames behind 4-byte padding are read, back-to-back frames unchanged');

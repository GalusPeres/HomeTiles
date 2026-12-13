# ESP-Hosted 3.3.7 RX/PSRAM fixes + SDIO deadlock recovery

These RISC-V objects are rebuilt from the exact ESP-Hosted release the
ESP32-P4 Arduino core 3.3.7 libraries ship (`espressif__esp_hosted 2.11.6`,
esp-hosted-mcu commit `74f5e7d64ae97a4957a1c5c88bcd23c9447ccdfa`) with
the relevant changes from Espressif's upstream fix commits applied:

- `a914274d10e8f0e754b5902c7867ff96cea4a8b9` ("fix(sdio): gracefully
  drop packets on RX mempool exhaustion")
- `971cf0d859073c4839d3b7b87bdae4c68240883c` ("fix(sdio): throttle RX
  mempool drop log to burst start/recovery")
- `d7ebe00a22e618e47a2b89f7569d5ed37163fa1e` ("fix: buffer allocation
  improvements from the audit")
- `da48eef4cb653d9eb2070644d2ea7c9a90d3fa9f` (ESP-Hosted 2.12.8,
  `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM`), backported to the P4-only
  Arduino 3.3.7 objects.
- `a8204f950927c17ecf6d737927cf34b4200ffbd3` (ESP-Hosted 2.12.12,
  "fix(sdio): recover a dropped RX read instead of deadlocking"), backported
  without the unrelated example/RPC changes from that aggregate commit.

- `guition-jc8012-rx-single-block.patch`: enables Espressif's dormant RX
  transfer-size workaround for the exact Guition JC8012P4A1 V1 build. Large
  C6-to-P4 reads are issued as individual 512-byte CMD53 transactions. The
  v0.6.8b6 field test ran both camera streams at 15-20 FPS and completed Web
  Admin OTA without the previous `0x109` CRC / `0x107` timeout cascade. The
  V1 build retains the separately tested 1-bit/40MHz bus configuration; no
  other device receives either change.

- `issue-167-sdio-workarounds.patch`: experimental backport of the two
  ESP32-P4/ESP32-C6 workarounds reported in upstream issue #167. The
  `TOKEN_RDATA` counter is read as four CMD52 single-byte transactions
  instead of one CMD53 byte-mode transaction, and host-to-C6 transfers use
  exact-length CMD53 byte mode instead of padded block-only writes. These
  changes avoid the two C6 SLC transaction shapes reported to wedge under
  sustained traffic. They are not yet an official Espressif fix.
- `rx-short-tail-cmd53.patch`: targeted 8-inch field A/B for the remaining
  receive-side transaction shape after a long camera run ended with
  `packet size[1502]>[86]`. Host RX no longer rounds the whole stream delta
  up to a 512-byte CMD53 block transfer. Full blocks are followed by a short
  byte-mode tail, retaining the ESP port's required four-byte alignment.
  The double buffer explicitly reserves those zero-to-three alignment bytes,
  and corrupt deltas that would overflow the port's 16-bit transfer length
  fail as a transport error. This deliberately does not add parser
  reassembly, so the first field test can attribute the result to the RX
  transaction change.
- `pkt-len-pending-rx-recovery.patch`: checks the complete raw 32-bit
  `PKT_LEN` word for a true `0xFFFFFFFF` bus fault before applying the 20-bit
  counter mask. The legal low-20-bit value `0xFFFFF` is no longer discarded.
  The RX task also drains pending data and retries allocation without waiting
  for an interrupt edge which it has already acknowledged.
- `sdio_drv.c`: `sdio_rx_get_buffer()` returns NULL instead of `assert(*buf)`
  on allocation failure and now retries that same pending read after 1 ms.
  Field crash fixed: `assert failed: sdio_rx_get_buffer sdio_drv.c:896 (*buf)`
  (waveshare_touch_lcd_8, v0.4.14, task `sdio_read`).
  Streaming RX now skips only the packet whose `pkt_rxbuff` allocation failed
  instead of asserting, and logs one OOM-start/OOM-end pair per exhaustion
  burst. Field crash fixed: `assert failed: sdio_push_data_to_queue
  sdio_drv.c:964 (pkt_rxbuff)` (waveshare_touch_lcd_8, v0.5.6, tasks
  `sdio_rx_buf` and `loopTask`). The shared SDIO TX mempool allocation also
  fails gracefully instead of asserting.
- `port_esp_hosted_host_os.c`: `hosted_realloc()` uses libc `realloc` instead
  of malloc + memcpy(newsize), which over-read the old block by the growth
  delta (heap over-read; the serial RX reassembly buffer grows through it).
  Aligned ESP-Hosted transport/mempool allocations now try DMA-capable PSRAM
  first and retain the original internal-DMA allocation as a fallback. This is
  Espressif's upstream P4 solution for memory-intensive sustained video and
  keeps the internal DMA heap available for lwIP, MQTT, and the display.

Build verification: a rebuild containing only the previous HomeTiles
backports matches the previous repository object opcode-for-opcode
(remaining diffs are path-string offsets only) and has an identical symbol
table. The issue #167 build then changes only `sdio_drv.c`: the four CMD52
reads are compiled into `sdio_write_task`, and the block-padding branch is
compiled out while the RX block-transfer setting remains unchanged. The
subsequent short-tail A/B object also compiles out RX 512-byte padding, keeps
the four-byte port alignment, and contains the overflow guard and a distinct
startup marker.
The patched objects remove four fatal allocation asserts from the affected
SDIO RX/TX paths, add `realloc` as an undefined symbol (resolved by newlib/ESP
heap), and call `heap_caps_aligned_alloc()` first with
`MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT`, then with the original
internal-DMA capabilities if PSRAM allocation fails. The a8204 backport adds
no new undefined symbol; normal and `-Wall -Wextra` builds are byte-identical.

The field diagnostics deliberately use sparse ERROR-level markers because
Arduino's precompiled ESP-Hosted component removes lower log levels. Startup
prints `HomeTiles SDIO RX recovery active` and
`HomeTiles SDIO RX 512-byte padding disabled`; legal `0xFFFFF`, pending-drain,
allocation-retry, and true raw-bus-fault counters are logged for the first
four hits and then at powers of two. `hometiles_sdio_get_rx_diag()` exposes a
lock-free snapshot to the persistent HomeTiles network-wedge report. It never
takes the possibly stalled SDIO mutex.

Toolchain: crosstool-NG esp-14.2.0_20251107 (riscv32-esp-elf-gcc 14.2.0),
compiled with each variant's shipped `flags/` + `qio_qspi/include/sdkconfig.h`
plus `-Os`. The firmware workflow injects the objects into each precompiled
core archive and verifies the result before compiling. Absolute compile paths
remain in DWARF/`__FILE__`, so the full object SHA below identifies these exact
artifacts; opcode/symbol verification is used for rebuild comparison.

## Per-device release variants

The CMD53 short-tail change is still an 8-inch field experiment and must not be
silently promoted to every ESP32-P4 image:

- `repo-short-tail` uses the fully patched `sdio_drv.c.obj` below and is built
  only as a clearly named, non-release Waveshare 8-inch A/B artifact until a
  24-48 hour camera soak has passed without a wedge.
- `repo-a8204` uses the checked-in `baseline-a8204` SDIO object while retaining
  the common RPC, allocation, PSRAM, PKT_LEN, and pending-drain fixes, plus the
  ESP-Hosted 3.x RX backport below. It is the default published release
  variant for the other ESP32-P4 targets.
- `repo-guition-jc8012-rx-single-block` uses the `repo-a8204` SDIO driver plus
  the field-validated single-block port object. It is selected automatically
  only for `guition_jc8012p4a1`, whose profile is fixed to pre-v3 P4 silicon.
  The stock port object is injected for every other pre-v3 profile so local
  sequential builds cannot inherit the Guition workaround.
- The ESP32-S3 target uses native WiFi and links no ESP-Hosted object.

The local build helper selects the Guition single-block variant only for the
exact V1 profile and otherwise defaults to the release-safe a8204 variant. A
short-tail test build must select `-EspHostedRxVariant repo-short-tail`
explicitly. GitHub Actions verifies the final per-device binary markers. The
baseline and device-specific object hashes are:

- `baseline-a8204/esp32p4-libs/sdio_drv.c.obj`
  - SHA-256: `2ffab952ee9ca2eae4a54b67de45556acc841e0095802f945ad5d444dc340d8d`
- `baseline-a8204/esp32p4_es-libs/sdio_drv.c.obj`
  - SHA-256: `177379e5acda837c0dbc566f77ad1810e02ddba64bfa36b49b422d29bdafb316`
- `baseline-a8204/esp32p4_es-libs/port_esp_hosted_host_sdio.c.obj`
  - SHA-256: `e6b84ebf980aa117ab73333b459d1c683a7803aee87e988592246202c5b8b598`
- `guition-jc8012-rx-single-block/esp32p4_es-libs/port_esp_hosted_host_sdio.c.obj`
  - SHA-256: `f3a569701af6e7483aa52778fcc5134ba90403e722b6eae002b9587973cc43ee`

- `pkt-len-pending-rx-recovery.patch`
  - SHA-256: `bfcb601c22c56db2768b2c90dd0fb38c38f1a766804156e3e1c8b29df8a8bae0`
- `rx-short-tail-cmd53.patch`
  - SHA-256: `094d919d45d37ea2e280f0164dc8558417fdfbb27d4c414c87e91dd892cbeba2`
- fully patched `sdio_drv.c` source
  - SHA-256: `bd385c4aa4c88d4e05a4433e1618ad121dd1bb967f9e3afb5e4bf73156621617`

- `esp32p4-libs/sdio_drv.c.obj`
  - SHA-256: `bd37eac387ec44c1f124304108136fb33765f8b6da39ba4c51d31f99a5684a6f`
- `esp32p4-libs/port_esp_hosted_host_os.c.obj`
  - SHA-256: `f82f73b3af661fec2b5908924349c0f2db1d557cb2a959b7db4d6927ef374828`
- `esp32p4_es-libs/sdio_drv.c.obj`
  - SHA-256: `ca63bcf8c5da34d14f65bc4f729cc55b49b38c60cf6493c03b9ee41eb3da6cab`
- `esp32p4_es-libs/port_esp_hosted_host_os.c.obj`
  - SHA-256: `d4d88a04edcd6f7de78f63a75df0d296ba0531ffc3182e73795ce3a687043ab4`

## ESP-Hosted 3.x RX backport (issues #181, #168)

`rx-drain-wait-empty-window.patch` brings two receive rules from ESP-Hosted
3.x (`host/mcu/eh_host_mcu_transport/src/eh_host_bus_sdio.c`, v3.1.0) to the
release SDIO object. The field logs of the JC1060P470C V3 (#181) and the
JC4880P443 rev3 (#168) lost the C6's RPC answers about 430 ms after the
link started, at 40, 20 and 10 MHz alike:

- A header with zero length and zero offset is an empty read window
  ("phantom RX read" in 3.x). 2.11.6 logged it as "Dropping packet(s) from
  stream" plus "Failed to push data to rx queue" from the drain task. Each
  ERROR line kept that task busy for milliseconds. The window is now skipped
  quietly, with a rate-limited count.
- When a read is complete but the drain task still owns the other buffer,
  2.11.6 discarded the whole read ("task still writing Rx data to queue!"),
  RPC answers included. The read task now parks the read for up to 40 ms, as
  3.x does. The bus stays idle meanwhile, so the C6 keeps later frames in its
  send queue. It drops only when the drain task is stuck past that time.
- Remaining stream drops log the 12 header bytes. Every new line is
  rate-limited (first four hits, then powers of two). The start marker is
  `HomeTiles SDIO RX parks reads for the drain task and skips empty windows
  (ESP-Hosted 3.x)`.

Rebuild recipe, verified on 2026-12-13:

- Start from 2.11.6 `sdio_drv.c`.
- Apply the `sdio_drv.c` parts of the upstream commits a914274, 971cf0d and
  d7ebe00a, then `issue-167-sdio-workarounds.patch` and
  `pkt-len-pending-rx-recovery.patch`.
- Build with each variant's `flags/` response files and
  `qio_qspi/include` plus `-Os`.
- The result matched the previous `baseline-a8204` objects for both variants
  opcode-for-opcode with identical symbols. The only differences were the
  `__FILE__` path-string offsets.
- This patch then changes only `sdio_read_task`, `sdio_data_to_rx_buf_task`
  (with the inlined stream parser), `bus_deinit_internal` and the counters. It
  adds no undefined symbol and builds cleanly with `-Wall -Wextra`.
- `rx-drain-wait-empty-window.patch`
  - SHA-256: `20de19514e5ea78a188c07f09b98fbd4dff5ecb9d4a6179019fb1e5365fbaa82`
- patched `sdio_drv.c` source
  - SHA-256: `065bbbdbcd757b39843bf655c82c2a92274be4039a5dd663283940f52a03349f`

The 8-inch short-tail experiment keeps its older object and does not carry
this backport.

## Frame padding of co-processor firmware 3.x (issue #181)

`rx-frame-padding.patch` applies on top of the backport above. The C6
firmware 3.1.0 of the JC1060P470C V3 pads every frame of a read to a 4-byte
boundary; 3.x hosts read them in `sdio_push_aggr_to_queue`, which advances by
`(packet_size + 3) & ~3`. The 2.11.6 stream parser reads frames back to back,
landed one to three bytes early and dropped the rest of the read. The b826
field log shows it: `len[1]>max[1524] OR offset[521] != exp[12], Drop` with
`remaining=538` is two padding bytes, a 533-byte frame and three more.

- When the bytes at the read position cannot start a frame, up to three zero
  bytes are skipped if a frame that fits the rest of the read follows them.
- Fewer bytes than a header at the end of a read are padding. The parser no
  longer reads a header from the stale bytes behind them.
- Back-to-back frames (C6 firmware 2.3.2) never take the new path: it runs
  only where the old parser dropped the read.
- The line `HomeTiles SDIO RX frame padding skipped` is rate-limited like the
  other markers. The start marker is `HomeTiles SDIO RX follows 4-byte frame
  padding (co-processor firmware 3.x)`.

Built like the backport above. No undefined symbol is added, and the normal
and `-Wall -Wextra` builds are byte-identical.

- `rx-frame-padding.patch`
  - SHA-256: `9edef328d455b15172b6da7cc74cc2ed5373f8f259e5258d1354bf6949b1d671`
- patched `sdio_drv.c` source
  - SHA-256: `7864e00f8ee4acd3bb015a0bf158ee2d4e21a1c7b75e1965e234c0aea87273e8`

## RPC synchronization and UID routing

`rpc-sync-serialization.patch` fixes a separate ESP-Hosted 2.11.6 RPC
deadlock seen during concurrent P4/C6 WiFi state changes. The shipped core
posts a per-UID semaphore after placing every synchronous response into one
global three-entry FIFO. Concurrent waiters can therefore consume each
other's response. A response arriving after its waiter timed out remains in
that FIFO; three stale responses fill it, and the next blocking enqueue can
wedge the sole RPC RX task.

The backport serializes complete synchronous transactions and stores each
response directly in its UID slot. It also:

- allocates UIDs and changes response-table ownership under a short mutex;
- drops orphaned, duplicate, and mismatched responses instead of queueing
  them;
- linearizes response delivery against sync and async timeout cleanup;
- keeps request buffers owned until TX has consumed their external pointers;
- atomically detaches request-owned handles before freeing them so a hard
  FreeRTOS task cancel cannot turn recovery cleanup into a double-free;
- rejects new sends during deinit and retains synchronization mutexes across
  deinit/reinit so blocked callers cannot use destroyed locks;
- snapshots event callbacks atomically across unregister/deinit races; and
- avoids dereferencing a request in `rpc_slave_if.c` after a failed send has
  released it.

The synchronous transaction lock is intentionally persistent. The core logs
`HomeTiles RPC sync serialization active (UID-routed responses)` during init;
the firmware build also requires this marker before accepting a P4 build.

Both objects were compiled from the exact 2.11.6 source baseline with each
Arduino 3.3.7 P4 variant's shipped flags and also compile cleanly with
`-Wall -Wextra`:

- `rpc-sync-serialization.patch`
  - SHA-256: `2dbd973415636fadee86285a3327756ba9c5cba8f33617d5fc9d0de1e8e798c3`
- patched `rpc_core.c` source
  - SHA-256: `ecf4860de2db542a5a985f76f5378c62ac4e95898649fa1cf9da9f7faf19c2aa`
- patched `rpc_slave_if.c` source
  - SHA-256: `f0fc68043b1a514d28d8696a9dc6c42768bad4abaa872b2f353290efc7a8088f`

- `esp32p4-libs/rpc_core.c.obj`
  - SHA-256: `3c94542e9e7a85ea079cbcc473a3542c3ba7f816da63543ccd5d5ab992f124a6`
- `esp32p4-libs/rpc_slave_if.c.obj`
  - SHA-256: `66c89f37c2235667b65be6b52b7dd75a86c2c26d55e9a94ef5c71dbbf9ce0cb5`
- `esp32p4_es-libs/rpc_core.c.obj`
  - SHA-256: `3eda43c1efc997d640dd219096ebb04cd6075039678bbfd27dee203787571f80`
- `esp32p4_es-libs/rpc_slave_if.c.obj`
  - SHA-256: `703bf28301ec771bff0a6451b60cbb20cf4279703b027cc54bf5186661d65b9a`

## Missing RPC answers (issues #168, #181)

`rpc-missing-response-checks.patch` keeps the 2.11.6 RPC wrappers from
copying out of a response that never arrived. After an RPC timeout the
response is NULL, and 2.11.6 still read from it in three places:

- `rpc_wifi_get_config`: issue #168, a load access fault at 0x14 after
  "Response not received for [0x11d](Req_WifiGetConfig)"
- `rpc_wifi_get_ps`
- `rpc_wifi_ap_get_sta_list`

Upstream added these checks with 00985b1 ("Check for valid parameters").

From 6842af4d70 (2.12.13) the patch also takes the parse-failure statuses in
`rpc_rsp.c` (missing AP record, list allocation failure) and the
count/capacity handling of the scan and AP-info wrappers.

A missing answer logs `HomeTiles RPC %s: no answer from the co-processor,
nothing copied` with the wrapper's name. A failure status from the C6 (for
example, no AP while disconnected) stays quiet.

Both files rebuilt from 2.11.6 without the patch match the stock 3.3.7 archive
members opcode-for-opcode with identical symbols. The only differences are
`__FILE__` path-string offsets. With the patch, only the seven touched
functions change. No undefined symbol is added, and the build is clean with
`-Wall -Wextra`. The objects sit beside the other RPC objects and are injected
for every P4 variant.

- `rpc-missing-response-checks.patch`
  - SHA-256: `7b6ae9fc6eba030895b31026d27b889886c54d2600e309e548afcd4542853b25`
- patched `rpc_wrap.c` source
  - SHA-256: `8791608b0c1df204a830791596af3f7a3910ca60ac926de4a89b26d30441b777`
- patched `rpc_rsp.c` source
  - SHA-256: `2dd9bd57371f106b2e7be6d1c5bffd10a0a0c2c2cd4d9e7ccf93bb0e70fe0408`
- `esp32p4-libs/rpc_wrap.c.obj`
  - SHA-256: `bc0d43adbdd189681bb6d44bb73ce28af0e395bf20638c0ee587c39dd1326f60`
- `esp32p4-libs/rpc_rsp.c.obj`
  - SHA-256: `a103f32e71ce9b7c8a332b0fb9292992424861e9a11dafb785fefc93e50f507c`
- `esp32p4_es-libs/rpc_wrap.c.obj`
  - SHA-256: `3e0d9373c2680836010c5b58237469fcb1b7a2b8e2a5da7ae9fd7ba8eb3ac2d7`
- `esp32p4_es-libs/rpc_rsp.c.obj`
  - SHA-256: `d0b863aa82ef85f8c21ca2a8fca511f43a984be97213b4e28cd2db8c95d04dfd`

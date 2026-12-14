# ESP-Hosted 2.13.1 fixes for arduino-esp32 4.0.0

arduino-esp32 4.0.0 (ESP-IDF 6.1.1, lib-builder `1088015`) ships
`espressif__esp_hosted 2.13.1` (esp-hosted-mcu tag `v2.13.1`, commit
`0e8d0e3`). That release already contains every upstream fix HomeTiles had
backported to the 2.11.6 objects of Arduino 3.3.7: the RX/TX allocation
asserts (`a914274`, `971cf0d`, `d7ebe00a`, `7fd4920`), the PSRAM mempool
option (`da48eef`), the dropped-read recovery (`a8204f9`, raw `PKT_LEN` check
and pending drain), the `realloc` fix and the RPC parameter checks (`00985b1`,
`6842af4d70`). These objects add only what 2.13.1 still lacks.

## Objects

| Object | Change |
| --- | --- |
| `sdio_drv.c.obj` | `hometiles-rx-rpc-2.13.1.patch` (SDIO part) and `issue-167-sdio-workarounds-2.13.1.patch` |
| `rpc_wrap.c.obj` | `hometiles-rx-rpc-2.13.1.patch` (RPC part) |
| `port_esp_hosted_host_os.c.obj` | unchanged 2.13.1 source built with `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=1` |
| `rpc_core.c.obj`, `rpc_slave_if.c.obj` | `rpc-sync-serialization-2.13.1.patch` |
| `guition-jc8012-rx-single-block/.../port_esp_hosted_host_sdio.c.obj` | `guition-jc8012-rx-single-block.patch`, exact Guition V1 only |
| `stock/.../port_esp_hosted_host_sdio.c.obj` | the shipped object, restored for every other pre-v3 profile |

- SDIO RX, issues #181 and #168: a complete read is parked for up to 40 ms
  while the drain task still owns the other buffer (ESP-Hosted 3.x does the
  same) instead of being dropped; an empty read window is skipped quietly;
  frames padded to 4 bytes by co-processor firmware 3.x are read; dropped
  streams log their header. Markers: `HomeTiles SDIO RX on ESP-Hosted 2.13.1`,
  `HomeTiles SDIO RX parks reads for the drain task and skips empty windows
  (ESP-Hosted 3.x)`, `HomeTiles SDIO RX follows 4-byte frame padding
  (co-processor firmware 3.x)`.
- RPC: `rpc_wifi_get_ps` and `rpc_wifi_ap_get_sta_list` still read from a
  missing answer in 2.13.1; they now log `HomeTiles RPC %s: no answer from the
  co-processor, nothing copied` like `rpc_wifi_get_config`.
- Buffers: aligned transport allocations try DMA-capable PSRAM first and keep
  internal DMA RAM as the fallback (the 3.3.7 behaviour).

The 8-inch short-tail experiment has no 2.13.1 object.

## RPC synchronization

2.13.1 added mutexes around its response tables, but still puts every
synchronous answer into one global three-entry FIFO and then posts the
waiter's semaphore. Concurrent waiters can take each other's answer, and an
answer that arrives after its waiter timed out stays in the FIFO; three of
them fill it and the next blocking enqueue wedges the only RPC RX task.

`rpc-sync-serialization-2.13.1.patch` is the 3.3.7 fix (serialized
synchronous transactions, answers stored in their UID slot, orphaned,
duplicate and mismatched answers dropped, response delivery linearized
against timeouts, request buffers owned until TX consumed them, persistent
mutexes, atomic event callback snapshots), merged three-way from the 2.11.6
base (esp-hosted-mcu `74f5e7d6`) onto 2.13.1 with these changes:

- The RPC threads stop as in 2.13.1: they park at a safe point
  (`serial_drv_stop()` wakes the reader) and are deleted only then. The wait
  is bounded (5 s per thread); a thread that did not park is deleted while
  `rpc_core_deinit()` holds the table mutex, as before.
- `rpc_core_deinit()` no longer holds the table mutex while the threads
  park; a sender in an RPC thread gives up on the transaction or send mutex
  within 100 ms once the core stops, so it cannot block that thread.
- 2.13.1 semaphores take milliseconds (2.11.6: seconds): the response wait
  uses `SEC_TO_MILLISEC()`.
- `rpc_core_init()` calls `serial_drv_start()`: the 2.13.1 serial driver
  refuses reads and writes until it is started.
- 2.13.1's own table mutexes are not used: the persistent `rpc_table_mutex`
  covers both tables and the UID allocation.

Marker: `HomeTiles RPC sync serialization active (UID-routed responses)`.

## Build

`riscv32-esp-elf-gcc` 15 from `esp-rv32` 2512 of arduino-esp32 4.0.0, with
each variant's `flags/c_flags`, `flags/defines`, `flags/includes` (with
`-iprefix`), `qio_qspi/include` and `-Os`, plus the component's private include
directories. Rebuilding the unchanged 2.13.1 sources this way gives the
shipped objects with identical symbol tables and sizes; the only differences
are `__FILE__` string offsets. The patched objects add no undefined symbol and
build without warnings with `-Wall -Wextra`.

## SHA-256

Patch hashes are taken over LF text.

- `esp32p4-libs/port_esp_hosted_host_os.c.obj`: `091070684d14180c2c44ced519c1e01e786e49f9a66a83634b06dc3ac655178b`
- `esp32p4-libs/rpc_core.c.obj`: `377215a4d4338211e86aab8ec1385022a59092f2089c6f1cbe35bc05fc473a5f`
- `esp32p4-libs/rpc_slave_if.c.obj`: `2fc0faa096e5130b0cc129506362fc6116e870aafaf98874711915ee2df9f245`
- `esp32p4-libs/rpc_wrap.c.obj`: `1c5ab5a4f7f1e6f45196ffbd4cdaa2997370663b700df6e5f1bb1c9ba114ed81`
- `esp32p4-libs/sdio_drv.c.obj`: `d41f2a8f7c271c03a6f9cad821b4864b4c2f4ff6bffea31ddf4e55b241b16783`
- `esp32p4_es-libs/port_esp_hosted_host_os.c.obj`: `77c188821f525b2b533ce96f3e44da0d4f4aa58360bb822e5c97849c566d5316`
- `esp32p4_es-libs/rpc_core.c.obj`: `4167d16f5a92195c62cd049b3e2aa8185e646ee7be6b64d4fa2799e693abef9c`
- `esp32p4_es-libs/rpc_slave_if.c.obj`: `d3b383a87aef8f0e40fd5853de417298e08cc1f66a141a618f2b2ec784c035a2`
- `esp32p4_es-libs/rpc_wrap.c.obj`: `88f721f59c4b6a210314a3f73bc69ef0a45e85b2a6e2b358f609918342191adf`
- `esp32p4_es-libs/sdio_drv.c.obj`: `48dcd9c744e8a97a63c32d7c38ec2b69d4735c66b57d72711b36815ab29084b7`
- `guition-jc8012-rx-single-block.patch`: `2f574ce565a85cf798f446af9c9b32438bd249f9bb370cabb5921c46b596507c`
- `guition-jc8012-rx-single-block/esp32p4_es-libs/port_esp_hosted_host_sdio.c.obj`: `e53d364ae383cd8422dac2f44fe986ab8edeea09bba75ede61dc1c265bef200b`
- `hometiles-rx-rpc-2.13.1.patch`: `005244c0777d3aa00befcbdc119b82907c27b60756d7162ec87728bea3633337`
- `issue-167-sdio-workarounds-2.13.1.patch`: `ecca126ec1d7dfd7d1af3dd71d1d0831bfc451f9b93c7123c32b55f45e53e3d6`
- `rpc-sync-serialization-2.13.1.patch`: `f03eff3c326191656ddb06c90c6aa2fef95afb452b4d5cd3a28184e381b0181a`
- `stock/esp32p4_es-libs/port_esp_hosted_host_sdio.c.obj`: `58ee1c379d6e2de1424ee5bbe5b7d3dbaf62718e2d0f98a4e7bbfca8f28728c8`

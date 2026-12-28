# Cache-safe P4 camera interrupt (arduino-esp32 4.0.0)

ESP-IDF 6.1.1 (`051e4c4eb20`, arduino-esp32 4.0.0) builds the DSI display and
the DW-GDMA interrupt cache-safe (`CONFIG_LCD_DSI_ISR_CACHE_SAFE`,
`CONFIG_DW_GDMA_ISR_IRAM_SAFE`, `CONFIG_DW_GDMA_OBJ_DRAM_SAFE`), so the 3.3.7
display object (blue flash during flash writes) is no longer needed. The
camera half still is: the CSI receiver shares the DW-GDMA interrupt, and its
IRAM callback `csi_dma_trans_done_callback` calls
`dw_gdma_channel_config_transfer()`, which 6.1.1 still links into flash. A
camera frame that completes during a flash write would then fetch code from
the disabled cache.

| Object | Archive | Change |
| --- | --- | --- |
| `dw_gdma.c.obj` | `libesp_driver_dma.a` | `dw_gdma-config-transfer-iram.patch`: the function in IRAM with ISR-safe checks |
| `esp_cam_ctlr_csi.c.obj` | `libesp_driver_cam.a` | built with `CONFIG_CAM_CTLR_MIPI_CSI_ISR_CACHE_SAFE=1` |

Sources: `components/esp_driver_dma/src/dw_gdma.c` and
`components/esp_driver_cam/csi/src/esp_cam_ctlr_csi.c` at `051e4c4eb20`, built
with `esp-rv32` 2512 and each variant's `flags/` files, `qio_qspi/include` and
`-Os`. Rebuilding both unchanged files this way gives the shipped objects
with identical symbol tables and sizes. The patched objects add no undefined
symbol; `dw_gdma_channel_config_transfer` sits in `.iram1.0`.

`tools/apply-p4-camera-cache-safe-local.ps1` and the firmware workflow inject
them; a P4 firmware must contain `on_trans_finished callback not in IRAM`,
which only the cache-safe CSI object has. HomeTiles' CSI callbacks
(`src/video/local_camera/local_camera.cpp`) are `IRAM_ATTR` and touch internal
RAM only, as before.

## SHA-256

- `dw_gdma-config-transfer-iram.patch`: `d69e3838a6b1ae93acc640abada926909cf170040310aec9a4a6c79f659030fc`
- `esp32p4-libs/dw_gdma.c.obj`: `128a9208c4ba296c0e30e64f226f3c2ac18a13edb6f0416aff63ffc093fd9689`
- `esp32p4-libs/esp_cam_ctlr_csi.c.obj`: `0c5692b3fb2ff66824af34269390747fc933dcdbc3391732e5c005ae30a34de3`
- `esp32p4_es-libs/dw_gdma.c.obj`: `3f12e4179629f520504a7d234be7e349a4c2c64ba1053dfc82d3214e16bdabcd`
- `esp32p4_es-libs/esp_cam_ctlr_csi.c.obj`: `c2404f8a34643825f4f55a0ef2aefd87410a303227bb6196ff944c96eeb8de1b`

The objects carry neutral paths (`C:/build/____/...`) in place of the folders
they were compiled in: run `node tools/neutral-build-paths.mjs` after building
one anew, then write its new SHA-256 here.

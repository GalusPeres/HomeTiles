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
- `esp32p4-libs/dw_gdma.c.obj`: `466884f697472c0007aacae8f72b5283529aff89628c681eed195fed383c82d8`
- `esp32p4-libs/esp_cam_ctlr_csi.c.obj`: `fb7fecdcc21dfb254d9cb3b115d08137b46ab3d537d4a88c42959773d29ae9c0`
- `esp32p4_es-libs/dw_gdma.c.obj`: `c921e61e7455452034cfb795e1c67d9acb284a597e2c39acdd8a2867e0f54c78`
- `esp32p4_es-libs/esp_cam_ctlr_csi.c.obj`: `7ec2b0832dbb0d7d27643a135a39c4c0e372d893bd777ecfa24d0c42c5f16634`

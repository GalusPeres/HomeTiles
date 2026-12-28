# exFAT and GPT microSD cards (arduino-esp32 4.0.0)

FatFs R0.16 in ESP-IDF 6.1.1 (`051e4c4eb20`, arduino-esp32 4.0.0) is built
with `FF_FS_EXFAT 0` and `FF_LBA64 0`: it reads FAT12/16/32 volumes only, and
finds them only behind an MBR partition table. Every microSD card from 64 GB
on comes formatted with exFAT, Windows formats nothing above 32 GB as FAT32
with its own tools, and a FAT32 card partitioned with GPT was "not detected"
on a Guition JC1060P470C V3 until it was formatted again with MBR
(Discussion #193). The panel reported such cards like an empty slot.

`tools/arduino-core-fatfs-exfat.mjs` switches both on in every chip variant
(`esp32p4-libs`, `esp32p4_es-libs`, `esp32s3-libs`, `esp32s31-libs`):

- `include/fatfs/src/ffconf.h`: `FF_FS_EXFAT 1` and `FF_LBA64 1` (GPT exists
  in FatFs only with 64-bit LBA, which in turn needs exFAT), marked in its
  first line. Long file names, which exFAT needs, are already on
  (`CONFIG_FATFS_LFN_STACK`, `FF_MAX_LFN 255`).
- `lib/libfatfs.a`: the four objects that change with it, `diskio.c.obj`,
  `ff.c.obj`, `vfs_fat.c.obj` and `vfs_fat_sdmmc.c.obj`. The other eight
  members build byte for byte the same (without debug information) and stay.

Partitions are found automatically (`VolToPart[]` in `diskio/diskio.c` maps
every drive to partition 0, "auto detection"), so the first FAT or exFAT
volume of a GPT card mounts like one behind an MBR.

## Build

Sources: `components/fatfs` of espressif/esp-idf at
`051e4c4eb20346e043cdd47bc388fde75ff8af63` (v6.1.1), its `src/ffconf.h`
changed by `patchFfconf()` of the tool, so the objects and the header the
sketch sees are the same. Its headers are identical to the ones each variant
ships in `include/fatfs`. Toolchain 2512: `riscv32-esp-elf-gcc` for the P4,
P4 ES and S31 variants, `xtensa-esp32s3-elf-gcc` for the S3 (the generic
`xtensa-esp-elf-gcc` does not know the S3 core). Each source is compiled from
a `build` folder beside `esp-idf`, passed as `../esp-idf/components/fatfs/<file>`
like the lib builder did, with

```
<gcc> -c @<variant>/flags/c_flags -Os @<variant>/flags/defines
  -I<fatfs>/src -I<fatfs>/diskio -I<fatfs>/vfs
  -iprefix <variant>/include/ @<variant>/flags/includes -I<variant>/<memory>/include
```

where `<memory>` is `qio_qspi` (P4, P4 ES, S3) or `qio_opi` (S31).

Check: the same command with the unchanged `ffconf.h` rebuilds all twelve
shipped objects of all four variants byte for byte once debug information is
stripped (`objcopy --strip-debug`; the S3 objects also with `qio_opi`). The
exFAT build gives no warning.

## Interfaces

- `ff_diskio_impl_t` (`diskio/diskio_impl.h`) passes sectors as `uint32_t`;
  only FatFs itself uses the 64-bit `LBA_t`. The card drivers, Arduino's SD
  library (`sd_diskio.cpp`) and the wear-levelling driver keep their
  interface; cards above 2 TB stay unsupported.
- No other archive of the four variants references a FatFs symbol
  (`nm -u` over every `lib/*.a`; `ff_register` in `libflite_g2p.a` is
  flite's own function). Code that uses FatFs types (`FSIZE_t` and `FIL`,
  `FATFS` and `FILINFO` layouts) is compiled from source against the patched
  header: Arduino's SD, SD_MMC and FFat libraries and HomeTiles' SD wrappers.
- Code size (P4, text and data): `ff.c` +9,967 bytes (exFAT allocation
  bitmap and directory sets, GPT header check, CRC32), `vfs_fat.c` +497.
- Stack: with long names on the stack, an exFAT name lookup adds a
  608-byte directory buffer (`MAXDIRB(255)`) to the FatFs call. HomeTiles
  reaches the card from the loop task (16 KB) and the start task (24 KB)
  only.

A firmware that links FatFs lists `.text.load_xdir` in its map; the local
build and the firmware workflow check it.

## SHA-256

- `esp32p4-libs/diskio.c.obj`: `9799976d252236b8e5a6cbd0207a6b244185dee6d1dc383b2f646c1d14e3c7fa`
- `esp32p4-libs/ff.c.obj`: `97572af3b612103aa72b36d7d5076bfd1b7b78889665e126135cced432f26d3c`
- `esp32p4-libs/vfs_fat.c.obj`: `60bf4500a9fcc2d9ef55cdbe510052be146a25e0d6d5f22c6f173ee13e1b8633`
- `esp32p4-libs/vfs_fat_sdmmc.c.obj`: `940aedea414778ed2441a2b0b0c7cd3685e1f9b6141d2ae9b1b60d300c6a2965`
- `esp32p4_es-libs/diskio.c.obj`: `527a2de292f0d2151b57602a66ec57091f27c2054d572cf01df02ebdbe72073c`
- `esp32p4_es-libs/ff.c.obj`: `c0a1d304cdd1afb5191ff3675d519e13dce29034ff498493e560a6649376e395`
- `esp32p4_es-libs/vfs_fat.c.obj`: `f3c344b8e7c74976a1c083b4e552cbc501184c2c95e7e28cccc6c82a50ce65a0`
- `esp32p4_es-libs/vfs_fat_sdmmc.c.obj`: `926beb803bd696489367fdcd17dabee137fe05bfb4f22bc4e929ea50bcb9cbd2`
- `esp32s3-libs/diskio.c.obj`: `ddc679e0cb02d7577c2e093ef3dc754c6ef009fc881f09d00e3adba88197ec72`
- `esp32s3-libs/ff.c.obj`: `54d57ee19df10cf9d5c50a5199c4fe4a113f9ef23cb2f3d2892aaa8a615ec3d9`
- `esp32s3-libs/vfs_fat.c.obj`: `e7ded6b8a33cc53a843340fa3b1f6883ec717019f733472d0e49cd58ec62441f`
- `esp32s3-libs/vfs_fat_sdmmc.c.obj`: `974c962db3c7e078b47aff17a7106815e0dad6751b0c140358c225703aa9ea46`
- `esp32s31-libs/diskio.c.obj`: `d163850c0f5d4503ad5dadf3bffa15483df214d9eaaead2f929075fe383ea671`
- `esp32s31-libs/ff.c.obj`: `b5f55a8daafa04924b7fe2c99df4b2b08fa2209e0c2e14410c7871685a2c4501`
- `esp32s31-libs/vfs_fat.c.obj`: `608ad227dbf0cfc00c565263f19863a93f984685c94fe75c5c8639d5c678a2fc`
- `esp32s31-libs/vfs_fat_sdmmc.c.obj`: `c684ee4677f51020cddb8c98d77389548b739c431fa73ef524e0a1b4d67c2000`

The objects carry neutral paths (`C:/build/____/...`) in place of the folders
they were compiled in: run `node tools/neutral-build-paths.mjs` after building
one anew, then write its new SHA-256 here.

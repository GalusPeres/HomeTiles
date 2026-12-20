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

- `esp32p4-libs/diskio.c.obj`: `63d530bf28e4516a7a700a19b67085b1cf8816d8eb8e1cde1192513a30dcd820`
- `esp32p4-libs/ff.c.obj`: `ec55e753052c9f4bd449f2ab86ddf1de6f70f071c605cfebbd478512af117a6e`
- `esp32p4-libs/vfs_fat.c.obj`: `af4e8dbd18c4517e7c3105c3446c04a73c76cef80a4adb7f8b844c97cd07c5e9`
- `esp32p4-libs/vfs_fat_sdmmc.c.obj`: `e6c631a34cc5c53e7c1f426b0b191fe27c238ee72ee68abd3e61c75a9eadbb50`
- `esp32p4_es-libs/diskio.c.obj`: `6f7e7ebcf083fba7f20b3beb1363157e85a670e722dbdab7a3cfff9c27f85aeb`
- `esp32p4_es-libs/ff.c.obj`: `9aaa4a93f1f96bb16967edb2bfa51d0538aa31a51f618b155fb12743e7a7a2eb`
- `esp32p4_es-libs/vfs_fat.c.obj`: `ad403a3d62189e9c3465d59bfd6bce07dd63882a02992bb3009b81000953b31d`
- `esp32p4_es-libs/vfs_fat_sdmmc.c.obj`: `a4f14fdf334e0d4536e08c7a5e3ab6ba2aff1126cad713990347bbf6e6c741a3`
- `esp32s3-libs/diskio.c.obj`: `ee30526b86c8f456a864294456db53d424fd80929564919ef10bc7dce0a427ff`
- `esp32s3-libs/ff.c.obj`: `02ee644ca13b55d6fa0f821e66b629f5be6c633d10d9f5ef2b927a0bf2476a0f`
- `esp32s3-libs/vfs_fat.c.obj`: `cfb8a5326e1d85962b29f587ea70ee4c0213177109dafcc1bfc19dc64afacada`
- `esp32s3-libs/vfs_fat_sdmmc.c.obj`: `ab8dd9566b6f0a92de0b2bb252068e7119491b1e87860dd2863befc953d74dec`
- `esp32s31-libs/diskio.c.obj`: `8acf0646dc4eba94fdb1cd257dba2f35e67e4cad7d6d01f3e69d7bcdb1db0ad7`
- `esp32s31-libs/ff.c.obj`: `31025c9d2881cdfa399e64703839d8b77cb6d2f6b58a1a6de0e3a29900114077`
- `esp32s31-libs/vfs_fat.c.obj`: `23544176f59fd7cdae90766e50dd3c2a07a539c5d54015e6815b74da7b76bac2`
- `esp32s31-libs/vfs_fat_sdmmc.c.obj`: `fd0cb2dc758016af498a24ce94d50919d1eb8459511368f1aadf8b4ba4192b8e`

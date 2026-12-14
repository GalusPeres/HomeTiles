# TensorFlow Lite Micro for arduino-esp32 4.0.0

arduino-esp32 3.3.7 shipped `espressif__esp-tflite-micro` 1.3.5 and
`espressif__esp-nn` 1.1.2 in its precompiled P4 libraries; 4.0.0 ships
neither. The P4 wake word (`src/audio/wakeword`, microWakeWord models) needs
them, so HomeTiles builds the same two versions itself:

- esp-tflite-micro `v1.3.5` (`5f31ea08cee30ef3c2a1dfe7357f4be4048bc044`)
- esp-nn `v1.1.2` (`596b08401a63da3a2e1b40868c442f582a99ae26`)

`build-tflm.sh` compiles the sources the components' CMakeLists list (ESP-NN
kernels replace the reference add, conv, depthwise_conv, fully_connected,
mul, pooling and softmax kernels; `-DESP_NN -DTF_LITE_STATIC_MEMORY`, C++14
without RTTI and exceptions, `-O3`, `depthwise_conv` at `-O2`, esp-nn at
`-O2`) with each variant's arduino-esp32 4.0.0 flags and `esp-rv32` 2512, into
one archive, stripped of debug information:

| Folder | Variant | `-march` |
| --- | --- | --- |
| `lib/esp32p4` | P4 v3.x (`esp32p4-libs`) | `rv32imafcb_..._xespv` |
| `lib/esp32p4_es` | P4 before v3 (`esp32p4_es-libs`) | `rv32imafc_..._xespv2p1` |

The two differ in the instruction set, so a build links the one of its
profile's silicon variant (`tools/build-firmware-local.ps1`, firmware
workflow: `-I include`, `build.extra_libs=-L lib/<variant> -lhometiles_tflm`).
`include/` holds the headers of both sources and of flatbuffers, gemmlowp,
ruy and kissfft as the component exports them.

Licenses: Apache-2.0 (esp-tflite-micro, esp-nn, flatbuffers, gemmlowp,
ruy), BSD-3-Clause (kissfft); texts in `licenses/`.

## SHA-256

- `lib/esp32p4/libhometiles_tflm.a`: `10c9be2b5ef77131e19a2ed763fa13457ab85da8eafeb147309353644a82afea`
- `lib/esp32p4_es/libhometiles_tflm.a`: `21c488ad47de197cdfd77a256b4f23ee029f9de16434b8e34462d75375f4b325`

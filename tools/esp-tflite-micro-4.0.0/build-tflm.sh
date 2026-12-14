#!/bin/bash
# Builds esp-tflite-micro 1.3.5 + esp-nn 1.1.2 for one arduino-esp32 4.0.0
# target into a single static library, with the component's own options.
# usage: build-tflm.sh <libs variant: esp32p4-libs|esp32p4_es-libs> <out dir> <esp-tflite-micro dir> <esp-nn dir> <arduino-esp32 4.0.0 tools dir>
#   esp-tflite-micro: git clone --depth 1 --branch v1.3.5 https://github.com/espressif/esp-tflite-micro.git
#   esp-nn:           git clone --depth 1 --branch v1.1.2 https://github.com/espressif/esp-nn.git
#   tools dir:        <arduino data>/packages/esp32/tools
# Then strip debug info (riscv32-esp-elf-strip --strip-debug) and copy the
# archive to lib/esp32p4 (esp32p4-libs) or lib/esp32p4_es (esp32p4_es-libs).
set -u
V="$1"; OUT="$2"; T="$3"; N="$4"; CORE="$5"
L="$CORE/$V/4.0.0"
BIN="$CORE/esp-rv32/2512/bin"
GCC="$BIN/riscv32-esp-elf-gcc.exe"; GXX="$BIN/riscv32-esp-elf-g++.exe"; AR="$BIN/riscv32-esp-elf-ar.exe"
mkdir -p "$OUT/obj"
INC="-I$(cygpath -m "$T") -I$(cygpath -m "$T")/third_party/gemmlowp -I$(cygpath -m "$T")/third_party/flatbuffers/include -I$(cygpath -m "$T")/third_party/ruy -I$(cygpath -m "$T")/third_party/kissfft -I$(cygpath -m "$N")/include -I$(cygpath -m "$N")/src/common"
COMMON="-DTF_LITE_STATIC_MEMORY -DTF_LITE_DISABLE_X86_NEON -DESP_NN -O3 -ffunction-sections -fdata-sections -fno-unwind-tables -fmessage-length=0 -Wno-unused-parameter -Wno-nonnull -Wno-maybe-uninitialized -Wno-missing-field-initializers -Wno-type-limits -Wno-stringop-overread -w"
SYS="-iprefix $L/include/ @$L/flags/includes -I$L/qio_qspi/include"
# TFLM sources as the component's CMakeLists lists them.
cd "$T"
KER=$(ls tensorflow/lite/micro/kernels/*.c tensorflow/lite/micro/kernels/*.cc 2>/dev/null | grep -v -E "/(add|conv|depthwise_conv|fully_connected|mul|pooling|softmax)\.cc$")
SRCS="tensorflow/lite/micro/debug_log.cc tensorflow/lite/micro/flatbuffer_utils.cc tensorflow/lite/micro/memory_helpers.cc
tensorflow/lite/micro/micro_allocation_info.cc tensorflow/lite/micro/micro_allocator.cc tensorflow/lite/micro/micro_context.cc
tensorflow/lite/micro/micro_interpreter_context.cc tensorflow/lite/micro/micro_interpreter_graph.cc tensorflow/lite/micro/micro_interpreter.cc
tensorflow/lite/micro/micro_log.cc tensorflow/lite/micro/micro_op_resolver.cc tensorflow/lite/micro/micro_profiler.cc
tensorflow/lite/micro/micro_resource_variable.cc tensorflow/lite/micro/esp/micro_time.cc tensorflow/lite/micro/micro_utils.cc
tensorflow/lite/micro/recording_micro_allocator.cc tensorflow/lite/micro/system_setup.cc
$(ls tensorflow/lite/experimental/microfrontend/lib/*.c tensorflow/lite/experimental/microfrontend/lib/*.cc 2>/dev/null)
$(ls tensorflow/lite/micro/tflite_bridge/*.c tensorflow/lite/micro/tflite_bridge/*.cc 2>/dev/null)
$KER
$(ls tensorflow/lite/micro/kernels/esp_nn/*.cc)
$(ls signal/micro/kernels/*.c signal/micro/kernels/*.cc signal/src/*.c signal/src/*.cc 2>/dev/null)
signal/src/kiss_fft_wrappers/kiss_fft_float.cc signal/src/kiss_fft_wrappers/kiss_fft_int16.cc signal/src/kiss_fft_wrappers/kiss_fft_int32.cc
tensorflow/lite/kernels/kernel_util.cc tensorflow/lite/micro/memory_planner/greedy_memory_planner.cc tensorflow/lite/micro/memory_planner/linear_memory_planner.cc
tensorflow/lite/micro/arena_allocator/non_persistent_arena_buffer_allocator.cc tensorflow/lite/micro/arena_allocator/persistent_arena_buffer_allocator.cc
tensorflow/lite/micro/arena_allocator/recording_single_arena_buffer_allocator.cc tensorflow/lite/micro/arena_allocator/single_arena_buffer_allocator.cc
tensorflow/lite/core/c/common.cc tensorflow/lite/core/api/flatbuffer_conversions.cc tensorflow/lite/core/api/tensor_utils.cc
tensorflow/lite/kernels/internal/common.cc tensorflow/lite/kernels/internal/quantization_util.cc tensorflow/lite/kernels/internal/portable_tensor_utils.cc
tensorflow/lite/kernels/internal/tensor_utils.cc tensorflow/lite/kernels/internal/tensor_ctypes.cc
tensorflow/lite/kernels/internal/reference/portable_tensor_utils.cc tensorflow/lite/kernels/internal/reference/comparisons.cc
tensorflow/compiler/mlir/lite/core/api/error_reporter.cc tensorflow/compiler/mlir/lite/schema/schema_utils.cc"
fail=0; n=0
for f in $SRCS; do
  [ -f "$f" ] || { echo "missing $f"; continue; }
  o="$OUT/obj/tflm_$(echo "$f" | tr '/.' '__').o"
  case "$f" in
    *.cc) opt="$COMMON"; [ "$f" = "tensorflow/lite/micro/kernels/esp_nn/depthwise_conv.cc" ] && opt="${COMMON/-O3/-O2}"
          "$GXX" "@$L/flags/cpp_flags" "@$L/flags/defines" $SYS $INC $opt -std=gnu++14 -fno-rtti -fno-exceptions -fno-threadsafe-statics -c "$f" -o "$o" 2>>"$OUT/errors.txt" || { fail=$((fail+1)); echo "FAIL $f"; } ;;
    *.c)  "$GCC" "@$L/flags/c_flags" "@$L/flags/defines" $SYS $INC $COMMON -c "$f" -o "$o" 2>>"$OUT/errors.txt" || { fail=$((fail+1)); echo "FAIL $f"; } ;;
  esac
  n=$((n+1))
done
# esp-nn: ANSI kernels plus the P4 convolution, -O2 as its component sets.
cd "$N"
for f in src/activation_functions/esp_nn_relu_ansi.c src/basic_math/esp_nn_add_ansi.c src/basic_math/esp_nn_mul_ansi.c \
  src/convolution/esp_nn_conv_ansi.c src/convolution/esp_nn_conv_opt.c src/convolution/esp_nn_depthwise_conv_ansi.c \
  src/convolution/esp_nn_depthwise_conv_opt.c src/fully_connected/esp_nn_fully_connected_ansi.c src/softmax/esp_nn_softmax_ansi.c \
  src/softmax/esp_nn_softmax_opt.c src/pooling/esp_nn_avg_pool_ansi.c src/pooling/esp_nn_max_pool_ansi.c src/convolution/esp_nn_conv_esp32p4.c; do
  o="$OUT/obj/espnn_$(echo "$f" | tr '/.' '__').o"
  "$GCC" "@$L/flags/c_flags" "@$L/flags/defines" $SYS $INC -O2 -Wno-unused-function -w -c "$f" -o "$o" 2>>"$OUT/errors.txt" || { fail=$((fail+1)); echo "FAIL $f"; }
  n=$((n+1))
done
rm -f "$OUT/libhometiles_tflm.a"
"$AR" rcs "$OUT/libhometiles_tflm.a" "$OUT"/obj/*.o
echo "compiled $n units, $fail failed; $(ls "$OUT"/obj/*.o | wc -l) objects"

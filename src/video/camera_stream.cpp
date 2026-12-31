#include "src/ui/shared/ui_surface_style.h"
#include "src/video/camera_stream.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>
#include <soc/soc_caps.h>

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/core/tasks/core_share.h"
#include "src/core/tasks/idle_gives_way.h"
#include "src/devices/device_select.h"
#include "src/network/network_manager.h"
#include "src/ui/shared/ui_theme.h"

// The ESP32-P4 decodes with its JPEG hardware and brings the popup's frames
// straight onto the panel. The ESP32-S31 has the same decoder, LVGL draws its
// frames. The ESP32-S3 RGB panels decode in software (esp_new_jpeg), the popup's
// frames beside the camera task, and LVGL draws them. The full screen is decoded
// straight into the framebuffer on all of them.
#if (defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S31)) && \
    defined(SOC_JPEG_DECODE_SUPPORTED) && SOC_JPEG_DECODE_SUPPORTED
#define CAMERA_STREAM_HW_JPEG 1
#elif defined(DEVICE_ESP32_S3_RGB_480)
#define CAMERA_STREAM_HW_JPEG 0
#endif
// The popup's frames go to the panel past LVGL (Device::displayTryFullFramePreview),
// byte-swapped for its PPA. Otherwise they are LVGL images in the panel's order.
#if defined(CONFIG_IDF_TARGET_ESP32P4)
#define CAMERA_STREAM_DIRECT 1
#else
#define CAMERA_STREAM_DIRECT 0
#endif

#if defined(CAMERA_STREAM_HW_JPEG)

#if CAMERA_STREAM_HW_JPEG
#include <driver/jpeg_decode.h>
#else
#include <esp_jpeg_dec.h>
#endif
#if !CAMERA_STREAM_DIRECT
// lvgl.h no longer exports the image caches' drop calls (LVGL 9.5+).
#include <misc/cache/instance/lv_image_cache.h>
#include <misc/cache/instance/lv_image_header_cache.h>
#endif
#include <WiFi.h>
#include <fcntl.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <lwip/tcp.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#if CAMERA_STREAM_HW_JPEG
#include "src/core/display/dma2d_arbiter.h"
#endif
#include "src/audio/speaker.h"
#include "src/core/firmware/firmware_version.h"
#include "src/devices/device.h"
#include "src/network/transport/network_transport.h"
#include "src/video/camera_geometry.h"
#include "src/video/frame_delay_line.h"
#if !CAMERA_STREAM_HW_JPEG
#include "src/devices/common/rgb_full_frames.h"
#include "src/video/picture_beside.h"
#include "src/video/picture_fit.h"
#include "src/ui/shared/upper_layers.h"
#endif
#include "src/video/stream_meter.h"
#include "src/video/tcp_ack_socket.h"

namespace {

constexpr uint16_t kWidth = camera_geometry::kWidth;
constexpr uint16_t kHeight = camera_geometry::kHeight;
#if defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B)
// Opened from a full page, no free PSRAM block holds 256 KB beside the popup
// frames. Frames of this panel are far below 128 KB (popup about 15 KB).
constexpr size_t kMaxJpegBytes = 128U * 1024U;
#else
constexpr size_t kMaxJpegBytes = 256U * 1024U;
#endif
// One buffer remains the protected LVGL fallback while PPA presents a second.
// A third buffer lets the decoder reserve the next frame instead of silently
// dropping it during that ~25 ms presentation window.
#if defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B)
// The 1024x600 panel with its 6x4 grid leaves about 1.1 MB PSRAM: three popup
// frames of 345 KB leave no room for the 256 KB JPEG input buffer. LVGL shows
// one while the decoder writes the other; frames arriving in between are
// dropped.
constexpr uint8_t kFrameBufferCount = 2;
#else
constexpr uint8_t kFrameBufferCount = 3;
#endif
// Wire format, socket helpers and the DMA headroom guard are shared with the
// built-in camera upload (src/video/tcp_ack_wire.h, tcp_ack_socket.h).
constexpr int kCameraReceiveBufferBytes = 4 * 1024;
constexpr size_t kCameraChunkBytes = tcp_ack::kChunkBytes;
// The largest chunk a Bridge may announce (camera_transport asks for 32 KB;
// the 8 KB of the wire contract stays the default and the fallback).
constexpr size_t kCameraMaxChunkBytes = 32 * 1024;
// Never outrank the MQTT worker on this core: both run one above the idle task,
// explicit yields within each frame share CPU time without slowing the JPEG/PPA
// path. Whoever stands there rests for the idle task (idle_gives_way.h).
constexpr UBaseType_t kCameraTaskPriority = tskIDLE_PRIORITY + 1;
constexpr uint32_t kCameraTaskStackBytes = 16384;
constexpr uint32_t kCameraConnectTimeoutMs = 4000;
constexpr uint32_t kSocketPollTimeoutMs = 250;
// A wait this long for the Bridge's next bytes is logged when it ends, at most
// once per interval (#116: the picture stalled for seconds before the stream
// ended; the line tells such a stall from a slow panel).
constexpr uint32_t kDataGapLogMs = 1000;
constexpr uint32_t kDataGapLogIntervalMs = 10000;
constexpr size_t kMinCameraDmaHeadroomBytes = tcp_ack::kMinCameraDmaHeadroomBytes;
constexpr uint32_t kDmaHeadroomGraceMs = tcp_ack::kDmaHeadroomGraceMs;
constexpr char kCameraScheme[] = "tcp://";
constexpr char kCameraRequestPrefix[] = "HTCAM/1 ";
constexpr const uint8_t (&kCameraHelloMagic)[4] = tcp_ack::kHelloMagic;
constexpr const uint8_t (&kCameraFrameMagic)[4] = tcp_ack::kFrameMagic;
constexpr const uint8_t (&kCameraAckMagic)[4] = tcp_ack::kAckMagic;
constexpr uint8_t kCameraMessageFrame = tcp_ack::kMessageFrame;
constexpr uint8_t kCameraMessageFlush = tcp_ack::kMessageFlush;
constexpr uint8_t kCameraMessageEnd = tcp_ack::kMessageEnd;
constexpr size_t kCameraHelloBytes = tcp_ack::kHelloBytes;
constexpr size_t kCameraFrameHeaderBytes = tcp_ack::kFrameHeaderBytes;
constexpr size_t kCameraAckBytes = tcp_ack::kAckBytes;

enum class FrameState : uint8_t {
  Free,
  Writing,
  Ready,
  Presenting,
  Displayed,
};

portMUX_TYPE g_state_mux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t g_task = nullptr;
volatile bool g_stop_requested = false;
bool g_release_buffers = false;
String g_url;
uint16_t* g_pixels[kFrameBufferCount] = {};
lv_image_dsc_t g_images[kFrameBufferCount] = {};
FrameState g_frame_states[kFrameBufferCount] = {};
int8_t g_displayed_index = -1;
uint32_t g_status_sequence = 0;
uint32_t g_ui_status_sequence = 0;
char g_status[96] = "";
bool g_status_error = false;
// Counted where pictures are decoded, on the S3 a task beside the camera task.
std::atomic<uint32_t> g_worker_frame_count{0};
std::atomic<uint32_t> g_no_write_buffer_drops{0};
uint32_t g_presented_frame_count = 0;
uint32_t g_presented_fps_ms = 0;
camera_sync::ShownGaps g_present_gaps;
uint64_t g_present_wait_total_us = 0;
uint64_t g_present_copy_total_us = 0;
uint32_t g_present_timed_frames = 0;
uint16_t g_corner_fill_swapped = 0;
bool g_direct_preview_logged = false;
uint8_t g_paths_logged = 0;
bool g_direct_fallback_logged = false;
// The worker's decode time, 2D-DMA wait and JPEG bytes for the Decode log;
// noted and taken under g_state_mux (the S3 decodes beside the camera task).
struct DecodeTimes {
  uint64_t total_us = 0;
  uint64_t wait_us = 0;
  uint64_t jpeg_bytes = 0;
  uint32_t pictures = 0;
};
DecodeTimes g_decode_times;
// Camera full screen (#65): frames in the panel's own size and orientation.
// The worker keeps the newest JPEG in one of two slots; the UI loop decodes
// it straight into the framebuffer (Device full frames, no PPA). g_full_mode
// is fixed per stream; g_full_shown ends with camera_stream_stop().
bool g_full_mode = false;
bool g_full_shown = false;
uint16_t g_full_width = 0;
uint16_t g_full_height = 0;
// Where the full frame on screen lies (camera_stream_take_shown()), and how
// large it is there: the panel's own size, in software the picture alone.
const uint16_t* g_full_on_screen = nullptr;
uint16_t g_full_shown_width = 0;
uint16_t g_full_shown_height = 0;
constexpr uint8_t kFullJpegSlots = 2;
uint8_t* g_full_jpeg[kFullJpegSlots] = {};
size_t g_full_jpeg_bytes[kFullJpegSlots] = {};
FrameState g_full_states[kFullJpegSlots] = {};
uint32_t g_full_frames = 0;
uint32_t g_full_failed = 0;
uint64_t g_full_decode_total_us = 0;
uint64_t g_full_wait_total_us = 0;
uint32_t g_full_log_ms = 0;
camera_sync::ShownGaps g_full_gaps;
// The stream ended on its own in a transport error (camera_transport falls
// back), and when the first frame of this stream was shown (switch timing).
volatile bool g_transport_failed = false;
uint32_t g_first_shown_ms = 0;
// Where the time until the first picture went, from the task's start on
// (camera_stream_log_opening()).
uint32_t g_started_ms = 0;
std::atomic<uint32_t> g_connected_after_ms{0};
std::atomic<uint32_t> g_first_bytes_after_ms{0};
std::atomic<uint32_t> g_first_read_after_ms{0};
// Set by the camera task when the stream ended on its own; the UI task then
// logs the Wi-Fi signal once (the radio query stays off the camera task).
volatile bool g_log_wifi_at_end = false;
// A pause asked for by camera_stream_debug_pause(), taken by the camera task
// before its next frame.
volatile uint32_t g_debug_pause_ms = 0;

#if CAMERA_STREAM_HW_JPEG
// Keep the engine alive across popup opens. Creating/deleting JPEG engines
// repeatedly churns the 2D-DMA pool shared with the display PPA.
jpeg_decoder_handle_t g_jpeg_decoder = nullptr;
#endif

// The popup's frame size in this stream.
uint16_t g_frame_w = kWidth;
uint16_t g_frame_h = kHeight;

// Pixels per row of a frame buffer: the hardware decoder writes 16-pixel steps
// of this frame's width (camera_geometry.h), the S3's software decoder the
// frame's width.
static inline uint16_t frame_stride() {
#if CAMERA_STREAM_HW_JPEG
  return static_cast<uint16_t>((g_frame_w + 15U) & ~15U);
#else
  return g_frame_w;
#endif
}

// A buffer holds this stream's frame and no more: PSRAM is short on the S3.
static inline size_t frame_buffer_bytes() {
  return static_cast<size_t>(frame_stride()) * ((g_frame_h + 15U) & ~15U) * sizeof(uint16_t);
}
size_t g_pixel_bytes = 0;  // of the buffers in g_pixels

// The newest JPEG of a still camera for the popup's next opening (the worker
// copies, the UI takes it over).
volatile bool g_keep_jpeg = false;
bool g_keep_copied = false;
uint32_t g_keep_copied_ms = 0;
constexpr uint32_t kKeepEveryMs = 5000;
constexpr size_t kKeepMaxBytes = 128U * 1024U;
uint8_t* g_kept_jpeg = nullptr;
size_t g_kept_bytes = 0;

static const i18n::Strings& camera_text() {
  return i18n::strings(configManager.getConfig().language);
}

static const char* status_log_name(const char* text) {
  if (!text || !text[0]) return "empty";
  const i18n::Strings& strings = camera_text();
  if (strcmp(text, strings.camera_frame_memory_failed) == 0) return "frame-memory-failed";
  if (strcmp(text, strings.camera_decoder_start_failed) == 0) return "decoder-start-failed";
  if (strcmp(text, strings.camera_invalid_response) == 0) return "invalid-response";
  if (strcmp(text, strings.camera_decoder_error) == 0) return "decoder-error";
  if (strcmp(text, strings.camera_ready) == 0) return "ready";
  if (strcmp(text, strings.camera_input_buffer_full) == 0) return "input-buffer-full";
  if (strcmp(text, strings.camera_connection_ended) == 0) return "connection-ended";
  if (strcmp(text, strings.camera_http_connecting) == 0) return "connecting";
  if (strcmp(text, strings.camera_url_open_failed) == 0) return "url-open-failed";
  if (strcmp(text, strings.camera_input_memory_failed) == 0) return "input-memory-failed";
  if (strcmp(text, strings.camera_buffering) == 0) return "buffering";
  if (strcmp(text, strings.camera_stream_stopped) == 0) return "stream-stopped";
  if (strcmp(text, strings.camera_empty_url) == 0) return "empty-url";
  if (strcmp(text, strings.camera_already_running) == 0) return "already-running";
  if (strcmp(text, strings.camera_task_start_failed) == 0) return "task-start-failed";
  return "dynamic";
}

static void set_image_source_without_redraw(lv_obj_t* image,
                                            const lv_image_dsc_t* source) {
  if (!image || !source) return;
  lv_display_t* display = lv_obj_get_display(image);
  const bool invalidation_was_enabled =
      display && lv_display_is_invalidation_enabled(display);
  if (invalidation_was_enabled) {
    lv_display_enable_invalidation(display, false);
  }
  lv_image_set_src(image, source);
  if (invalidation_was_enabled) {
    lv_display_enable_invalidation(display, true);
  }
}

static void set_status(const char* text, bool error = false) {
  Serial.printf("[CameraStream] Status%s: %s\n",
                error ? " ERROR" : "",
                status_log_name(text));
  portENTER_CRITICAL(&g_state_mux);
  snprintf(g_status, sizeof(g_status), "%s", text ? text : "");
  g_status_error = error;
  ++g_status_sequence;
  portEXIT_CRITICAL(&g_state_mux);
}

static void note_decode(uint32_t decode_us, uint32_t wait_us, size_t jpeg_bytes) {
  portENTER_CRITICAL(&g_state_mux);
  g_decode_times.total_us += decode_us;
  g_decode_times.wait_us += wait_us;
  g_decode_times.jpeg_bytes += jpeg_bytes;
  ++g_decode_times.pictures;
  portEXIT_CRITICAL(&g_state_mux);
}

static DecodeTimes take_decode_times() {
  portENTER_CRITICAL(&g_state_mux);
  const DecodeTimes times = g_decode_times;
  g_decode_times = DecodeTimes{};
  portEXIT_CRITICAL(&g_state_mux);
  return times;
}

static bool task_is_active() {
  portENTER_CRITICAL(&g_state_mux);
  const bool active = g_task != nullptr;
  portEXIT_CRITICAL(&g_state_mux);
  return active;
}

static void release_frame_buffers() {
  uint16_t* buffers[kFrameBufferCount] = {};
  portENTER_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
    buffers[i] = g_pixels[i];
    g_pixels[i] = nullptr;
    memset(&g_images[i], 0, sizeof(g_images[i]));
    g_frame_states[i] = FrameState::Free;
  }
  g_displayed_index = -1;
  portEXIT_CRITICAL(&g_state_mux);

  for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
    free(buffers[i]);
  }

  uint8_t* jpegs[kFullJpegSlots] = {};
  portENTER_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFullJpegSlots; ++i) {
    jpegs[i] = g_full_jpeg[i];
    g_full_jpeg[i] = nullptr;
    g_full_jpeg_bytes[i] = 0;
    g_full_states[i] = FrameState::Free;
  }
  portEXIT_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFullJpegSlots; ++i) {
    heap_caps_free(jpegs[i]);
  }
}

static bool ensure_full_slots() {
  for (uint8_t i = 0; i < kFullJpegSlots; ++i) {
    if (!g_full_jpeg[i]) {
      g_full_jpeg[i] = static_cast<uint8_t*>(heap_caps_aligned_alloc(
          64, kMaxJpegBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (!g_full_jpeg[i]) {
      release_frame_buffers();
      return false;
    }
    g_full_jpeg_bytes[i] = 0;
    g_full_states[i] = FrameState::Free;
  }
  return true;
}

static bool ensure_frame_buffers() {
  const size_t pixel_bytes = frame_buffer_bytes();
  // Kept buffers too small for this stream's frame make room (the caller's image
  // no longer shows them).
  if (g_pixels[0] && g_pixel_bytes < pixel_bytes) release_frame_buffers();
  for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
    // This stream's size on every buffer, kept or new.
    g_images[i].header.w = g_frame_w;
    g_images[i].header.h = g_frame_h;
    g_images[i].header.stride = frame_stride() * sizeof(uint16_t);
    if (g_pixels[i]) continue;

#if CAMERA_STREAM_HW_JPEG
    jpeg_decode_memory_alloc_cfg_t memory_config{};
    memory_config.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
    size_t allocated_bytes = 0;
    g_pixels[i] = static_cast<uint16_t*>(
        jpeg_alloc_decoder_mem(pixel_bytes, &memory_config, &allocated_bytes));
#else
    const size_t allocated_bytes = pixel_bytes;
    g_pixels[i] = static_cast<uint16_t*>(heap_caps_aligned_alloc(
        64, pixel_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
    if (!g_pixels[i] || allocated_bytes < pixel_bytes) {
      free(g_pixels[i]);
      g_pixels[i] = nullptr;
      Serial.printf("[CameraStream] No frame buffer %u of %u bytes: psram free=%uKB largest=%uKB\n",
                    static_cast<unsigned>(i), static_cast<unsigned>(pixel_bytes),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U),
                    static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024U));
      set_status(camera_text().camera_frame_memory_failed, true);
      release_frame_buffers();
      return false;
    }

    memset(g_pixels[i], 0, pixel_bytes);
    g_pixel_bytes = pixel_bytes;
    memset(&g_images[i], 0, sizeof(g_images[i]));
    g_images[i].header.magic = LV_IMAGE_HEADER_MAGIC;
#if CAMERA_STREAM_DIRECT
    g_images[i].header.cf = LV_COLOR_FORMAT_RGB565_SWAPPED;
#else
    // The RGB panels draw RGB565: LVGL copies these frames unconverted.
    g_images[i].header.cf = LV_COLOR_FORMAT_RGB565;
#endif
    g_images[i].header.w = g_frame_w;
    g_images[i].header.h = g_frame_h;
    g_images[i].header.stride = frame_stride() * sizeof(uint16_t);
    g_images[i].data_size = pixel_bytes;
    g_images[i].data =
        reinterpret_cast<const uint8_t*>(g_pixels[i]);
    g_frame_states[i] = FrameState::Free;
  }
  return true;
}

static int8_t acquire_write_buffer() {
  int8_t selected = -1;
  portENTER_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
    // One given away (camera_stream_take_shown()) has no pixels any more.
    if (g_frame_states[i] == FrameState::Free && g_pixels[i]) {
      selected = static_cast<int8_t>(i);
      break;
    }
  }
  // With only two buffers a Ready frame waits for LVGL: replacing it at once
  // takes it away before the UI loop can show it.
  if (selected < 0 && kFrameBufferCount > 2) {
    // A frame not yet shown by LVGL is safe to replace. The buffer currently
    // displayed is never written by the decoder task.
    for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
      if (g_frame_states[i] == FrameState::Ready) {
        selected = static_cast<int8_t>(i);
        break;
      }
    }
  }
  if (selected >= 0) {
    g_frame_states[selected] = FrameState::Writing;
  }
  portEXIT_CRITICAL(&g_state_mux);
  return selected;
}

static void publish_write_buffer(int8_t index) {
  if (index < 0 || index >= static_cast<int8_t>(kFrameBufferCount)) return;
  portENTER_CRITICAL(&g_state_mux);
  g_frame_states[index] = FrameState::Ready;
  portEXIT_CRITICAL(&g_state_mux);
}

static void release_write_buffer(int8_t index) {
  if (index < 0 || index >= static_cast<int8_t>(kFrameBufferCount)) return;
  portENTER_CRITICAL(&g_state_mux);
  if (g_frame_states[index] == FrameState::Writing) {
    g_frame_states[index] = FrameState::Free;
  }
  portEXIT_CRITICAL(&g_state_mux);
}

static void note_presented_frame() {
  ++g_presented_frame_count;
  const uint32_t now = millis();
  g_present_gaps.note(now);
  if (now - g_presented_fps_ms < 2000) return;

  const float fps =
      static_cast<float>(g_presented_frame_count) * 1000.0f /
      static_cast<float>(now - g_presented_fps_ms);
  if (g_present_timed_frames == 0) {
    Serial.printf("[CameraStream] Present: %.1f FPS\n", fps);
  } else {
    Serial.printf(
        "[CameraStream] Present: %.1f FPS wait=%.1fms ppa+cache+swap=%.1fms "
        "gap=%u-%ums\n",
        fps,
        static_cast<double>(g_present_wait_total_us) /
            static_cast<double>(g_present_timed_frames) / 1000.0,
        static_cast<double>(g_present_copy_total_us) /
            static_cast<double>(g_present_timed_frames) / 1000.0,
        static_cast<unsigned>(g_present_gaps.min_ms),
        static_cast<unsigned>(g_present_gaps.max_ms));
  }
  g_present_gaps.startLine();
  g_presented_frame_count = 0;
  g_presented_fps_ms = now;
  g_present_wait_total_us = 0;
  g_present_copy_total_us = 0;
  g_present_timed_frames = 0;
}

#if CAMERA_STREAM_HW_JPEG
static bool ensure_jpeg_decoder() {
  if (g_jpeg_decoder) return true;

  jpeg_decode_engine_cfg_t engine_config{};
  engine_config.intr_priority = 0;
  engine_config.timeout_ms = 500;
  const esp_err_t result =
      jpeg_new_decoder_engine(&engine_config, &g_jpeg_decoder);
  if (result != ESP_OK || !g_jpeg_decoder) {
    g_jpeg_decoder = nullptr;
    Serial.printf("[CameraStream] JPEG engine could not start: %s\n",
                  esp_err_to_name(result));
    set_status(camera_text().camera_decoder_start_failed, true);
    return false;
  }
  Serial.println("[CameraStream] JPEG hardware decoder ready");
  return true;
}
#endif

static uint16_t rgb888_to_swapped_rgb565(uint32_t rgb) {
  const uint16_t native = static_cast<uint16_t>(
      (((rgb >> 16U) & 0xFFU) >> 3U) << 11U |
      (((rgb >> 8U) & 0xFFU) >> 2U) << 5U |
      ((rgb & 0xFFU) >> 3U));
  return static_cast<uint16_t>((native << 8U) | (native >> 8U));
}

static void apply_rounded_frame_corners(uint16_t* pixels) {
  const uint16_t kCornerRadius = ui_surface_style::radius(camera_geometry::kCornerRadius);
  if (!pixels || kCornerRadius == 0 ||
      kCornerRadius * 2U > g_frame_w || kCornerRadius * 2U > g_frame_h) {
    return;
  }

  // LVGL's generic rounded child clipping blends the entire 752x424 image.
  // Masking only these four tiny corner quadrants preserves the same solid
  // popup surface while keeping the regular cache-coherent LVGL render path.
  const int32_t diameter = static_cast<int32_t>(kCornerRadius) * 2;
  const int32_t radius_squared = diameter * diameter;
  for (uint16_t y = 0; y < kCornerRadius; ++y) {
    const int32_t dy = diameter - 1 - static_cast<int32_t>(y) * 2;
    uint16_t* top = pixels + static_cast<size_t>(y) * frame_stride();
    uint16_t* bottom =
        pixels + static_cast<size_t>(g_frame_h - 1U - y) * frame_stride();
    for (uint16_t x = 0; x < kCornerRadius; ++x) {
      const int32_t dx = diameter - 1 - static_cast<int32_t>(x) * 2;
      if ((dx * dx) + (dy * dy) <= radius_squared) continue;
      top[x] = g_corner_fill_swapped;
      top[g_frame_w - 1U - x] = g_corner_fill_swapped;
      bottom[x] = g_corner_fill_swapped;
      bottom[g_frame_w - 1U - x] = g_corner_fill_swapped;
    }
  }
}

// Full screen: the newest JPEG goes into a free slot (or replaces the one
// still waiting); the UI loop decodes it (process_full_frame).
static bool queue_full_frame(const uint8_t* jpeg, size_t jpeg_bytes) {
  if (!jpeg || jpeg_bytes < 4 || jpeg_bytes > kMaxJpegBytes ||
      jpeg[0] != 0xFF || jpeg[1] != 0xD8 ||
      jpeg[jpeg_bytes - 2] != 0xFF || jpeg[jpeg_bytes - 1] != 0xD9) {
    Serial.printf("[CameraStream] Invalid JPEG frame: %u bytes\n",
                  static_cast<unsigned>(jpeg_bytes));
    set_status(camera_text().camera_invalid_response, true);
    return false;
  }
  int8_t slot = -1;
  portENTER_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFullJpegSlots && slot < 0; ++i) {
    if (g_full_jpeg[i] && g_full_states[i] == FrameState::Free) slot = static_cast<int8_t>(i);
  }
  for (uint8_t i = 0; i < kFullJpegSlots && slot < 0; ++i) {
    if (g_full_jpeg[i] && g_full_states[i] == FrameState::Ready) slot = static_cast<int8_t>(i);
  }
  if (slot >= 0) g_full_states[slot] = FrameState::Writing;
  portEXIT_CRITICAL(&g_state_mux);
  if (slot < 0) {
    ++g_no_write_buffer_drops;
    return true;
  }
  memcpy(g_full_jpeg[slot], jpeg, jpeg_bytes);
  portENTER_CRITICAL(&g_state_mux);
  g_full_jpeg_bytes[slot] = jpeg_bytes;
  g_full_states[slot] = FrameState::Ready;
  portEXIT_CRITICAL(&g_state_mux);
  note_decode(0, 0, jpeg_bytes);
  ++g_worker_frame_count;
  if (g_worker_frame_count == 1) {
    Serial.printf("[CameraStream] First full-screen frame: jpeg=%u bytes\n",
                  static_cast<unsigned>(jpeg_bytes));
    set_status(camera_text().camera_ready);
  }
  return true;
}

#if !CAMERA_STREAM_HW_JPEG
// Software decoding (ESP32-S3): Espressif's esp_new_jpeg with the S3's SIMD
// (arduino-esp32 4.0 ships 1.0.2; Tessera measured 33-37 ms a picture on the
// Guition 4848S040, against about 125 ms a popup frame with tjpgd here,
// build/analysis/2026-12-15-analyse.md). It writes native RGB565 rows one
// after another straight into a frame buffer, so a frame lies at its own
// width. Both sides a multiple of 8: one MCU row a call, with a tick between
// them, because the RGB panel scans its picture out of the same PSRAM. The full
// screen's always in one call: the UI's loop has nothing else to do then.
constexpr TickType_t kDecodeBreath = 1;
// What esp_new_jpeg took for the first picture and where (its log line).
size_t g_jpeg_internal_bytes = 0;
size_t g_jpeg_psram_bytes = 0;
// Internal RAM that stays free beside its work memory (jpeg_memory()). 56 KB
// until b61, then 34: once pages had followed the finger (their lists hold 27 KB)
// 46 KB were left, so the decoder fell back to PSRAM and took 90 ms instead of
// 79 (user log 2026-12-25). 30 since the full screen has no task for the decoder
// any more: with 34 its largest table lay outside (47 KB free, user log
// 2026-12-31). The stream itself ends below 24 KB.
constexpr size_t kJpegReserve = 30 * 1024;
constexpr uint32_t kJpegHomeRetryMs = 1000;

// One decoder for a stream's pictures (b61). Until b60 every picture opened
// two, one for its size and one to decode, each with its tables and work
// memory anew. jpeg_dec_parse_header() lets go of what the picture before left
// (Espressif's test_app decodes a stream of one size this way). Kept only for
// whole pictures of one size; another size and block mode start anew. The
// popup's belongs to the camera task and is closed at the stream's end, the full
// screen's to the UI's loop.
struct SoftJpegDecoder {
  explicit SoftJpegDecoder(bool always_whole) : always_whole(always_whole) {}

  const bool always_whole;
  jpeg_dec_handle_t handle = nullptr;
  bool blocks = false;
  uint16_t width = 0;
  uint16_t height = 0;
  jpeg_dec_io_t io{};
  // What it took once, when it was opened, and had no room for in internal RAM
  // (the rest is taken anew for every picture). A popup opened over a tile with
  // the camera's video begins while that one's decoder still has the room, and
  // was a third slower until it closed (user log 2026-12-31).
  size_t outside = 0;
  uint32_t outside_since_ms = 0;

  void close() {
    if (handle) jpeg_dec_close(handle);
    handle = nullptr;
    width = 0;
    height = 0;
  }

  // Ready for jpeg_dec_process(): the picture's size read, whole MCU rows in
  // block mode.
  jpeg_error_t begin(const uint8_t* jpeg, size_t jpeg_bytes) {
    if (handle && outside && millis() - outside_since_ms >= kJpegHomeRetryMs) {
      outside_since_ms = millis();
      // Anew once there is room for all of it.
      if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) >= kJpegReserve + outside) close();
    }
    const uint16_t kept_width = blocks ? 0 : width;
    const uint16_t kept_height = blocks ? 0 : height;
    if (blocks) close();
    jpeg_error_t error = parse(jpeg, jpeg_bytes, false);
    if (error != JPEG_ERR_OK) return error;
    const bool whole_mcus = !always_whole && width % 8U == 0U && height % 8U == 0U;
    const bool other_size = kept_width && (kept_width != width || kept_height != height);
    if (!whole_mcus && !other_size) return error;
    close();
    return parse(jpeg, jpeg_bytes, whole_mcus);
  }

 private:
  jpeg_error_t parse(const uint8_t* jpeg, size_t jpeg_bytes, bool as_blocks) {
    jpeg_error_t error = JPEG_ERR_OK;
    if (!handle) {
      jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
      config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
      config.block_enable = as_blocks;
      blocks = as_blocks;
      outside = 0;
      outside_since_ms = millis();
      const size_t psram_before = g_jpeg_psram_bytes;
      error = jpeg_dec_open(&config, &handle);
      if (error != JPEG_ERR_OK) {
        handle = nullptr;
        return error;
      }
      outside = g_jpeg_psram_bytes - psram_before;
    }
    io = {};
    io.inbuf = const_cast<uint8_t*>(jpeg);
    io.inbuf_len = static_cast<int>(jpeg_bytes);
    jpeg_dec_header_info_t header{};
    error = jpeg_dec_parse_header(handle, &io, &header);
    if (error != JPEG_ERR_OK) {
      close();
      return error;
    }
    width = header.width;
    height = header.height;
    return error;
  }
};
SoftJpegDecoder g_soft_decoder(false);
SoftJpegDecoder g_full_decoder(true);

static bool decode_jpeg_frame(const uint8_t* jpeg, size_t jpeg_bytes) {
  if (!jpeg || jpeg_bytes < 4 || jpeg_bytes > INT32_MAX ||
      jpeg[0] != 0xFF || jpeg[1] != 0xD8 ||
      jpeg[jpeg_bytes - 2] != 0xFF || jpeg[jpeg_bytes - 1] != 0xD9) {
    Serial.printf("[CameraStream] Invalid JPEG frame: %u bytes\n",
                  static_cast<unsigned>(jpeg_bytes));
    set_status(camera_text().camera_invalid_response, true);
    return false;
  }
  const int8_t index = acquire_write_buffer();
  if (index < 0) {
    ++g_no_write_buffer_drops;
    return true;
  }

  const uint32_t started_ms = millis();
  const uint32_t started_us = micros();
  SoftJpegDecoder& decoder = g_soft_decoder;
  jpeg_error_t error = decoder.begin(jpeg, jpeg_bytes);
  const bool readable = error == JPEG_ERR_OK;
  const uint16_t width = readable ? decoder.width : 0;
  const uint16_t height = readable ? decoder.height : 0;
  const bool size_ok = width == g_frame_w && height == g_frame_h;
  if (readable && !size_ok) {
    decoder.close();
    release_write_buffer(index);
    Serial.printf("[CameraStream] Invalid JPEG format: size=%ux%u, expected %ux%u\n",
                  static_cast<unsigned>(width), static_cast<unsigned>(height),
                  static_cast<unsigned>(g_frame_w), static_cast<unsigned>(g_frame_h));
    set_status(camera_text().camera_invalid_response, true);
    return false;
  }

  const bool blocks = readable && decoder.blocks;
  if (readable) {
    // Rows of 16 at most past the picture's last one (a last MCU row in
    // block mode): within the buffer, which holds the frame's size rounded
    // up to 16 rows (frame_buffer_bytes).
    const size_t needed = static_cast<size_t>(width) * ((height + 15U) & ~15U) * sizeof(uint16_t);
    int count = 1;
    if (needed > g_pixel_bytes) {
      error = JPEG_ERR_NO_MEM;
    } else if (blocks) {
      error = jpeg_dec_get_process_count(decoder.handle, &count);
    }
    uint8_t* out = reinterpret_cast<uint8_t*>(g_pixels[index]);
    size_t at = 0;
    for (int i = 0; error == JPEG_ERR_OK && i < count; ++i) {
      decoder.io.outbuf = out + at;
      error = jpeg_dec_process(decoder.handle, &decoder.io);
      if (error != JPEG_ERR_OK) break;
      at += static_cast<size_t>(decoder.io.out_size);
      if (at > g_pixel_bytes) error = JPEG_ERR_NO_MEM;
      if (blocks && i + 1 < count) vTaskDelay(kDecodeBreath);
    }
  }
  note_decode(micros() - started_us, 0, jpeg_bytes);
  if (error != JPEG_ERR_OK) {
    decoder.close();
    release_write_buffer(index);
    Serial.printf("[CameraStream] JPEG decode failed: esp_new_jpeg %d\n", static_cast<int>(error));
    set_status(camera_text().camera_decoder_error, true);
    return false;
  }

  apply_rounded_frame_corners(g_pixels[index]);
  publish_write_buffer(index);
  ++g_worker_frame_count;
  if (g_worker_frame_count == 1) {
    Serial.printf(
        "[CameraStream] First image decoded (esp_new_jpeg, %s, %u bytes of its memory internal, "
        "%u in PSRAM): jpeg=%u bytes %ux%u decode=%ums "
        "int=%uKB largest=%uKB psram=%uKB\n",
        blocks ? "blocks" : "whole", static_cast<unsigned>(g_jpeg_internal_bytes),
        static_cast<unsigned>(g_jpeg_psram_bytes), static_cast<unsigned>(jpeg_bytes),
        static_cast<unsigned>(width), static_cast<unsigned>(height),
        static_cast<unsigned>(millis() - started_ms),
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
        static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024U),
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
    set_status(camera_text().camera_ready);
  }
  return true;
}

// ---- The full screen, in the UI's loop ----
//
// The Bridge sends the whole picture without bars, any size within the panel
// (fit "inside", b26: the bars were almost half of each 480 x 480 frame) and
// turned as the UI lies on it. A 16:9 picture is as wide as the panel: its rows
// lie one after another in the framebuffer, where the decoder writes them.

// Which framebuffer is already black around a picture in this place.
struct FullAround {
  const uint16_t* frame = nullptr;
  picture_fit::Rect place;
};
FullAround g_full_around[2];
uint16_t g_full_turn = 0;
bool g_full_first_logged = false;
// A narrower picture is decoded here first, its rows then go over one by one.
uint16_t* g_full_narrow = nullptr;
size_t g_full_narrow_bytes = 0;

static uint16_t* full_narrow(size_t bytes) {
  if (g_full_narrow_bytes < bytes) {
    heap_caps_free(g_full_narrow);
    g_full_narrow = static_cast<uint16_t*>(heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    g_full_narrow_bytes = g_full_narrow ? bytes : 0;
  }
  return g_full_narrow;
}

static void close_full_decoder() {
  g_full_decoder.close();
  heap_caps_free(g_full_narrow);
  g_full_narrow = nullptr;
  g_full_narrow_bytes = 0;
}

// In the middle as one looks at it, on even pixels like the popup's picture
// that stands in for it (picture_fit::contained()); given as it lies in memory.
static picture_fit::Rect full_place(int32_t width, int32_t height) {
  const bool lies = g_full_turn == 90 || g_full_turn == 270;
  const picture_fit::Plane plane{lies ? g_full_height : g_full_width, lies ? g_full_width : g_full_height, g_full_width, g_full_turn};
  const int32_t w = lies ? height : width;
  const int32_t h = lies ? width : height;
  return picture_fit::in_memory(plane, {(plane.w - w) / 2 & ~1, (plane.h - h) / 2 & ~1, w, h});
}

static void black_around(uint16_t* frame, const picture_fit::Rect& place, uint32_t& waited_us) {
  FullAround* around = nullptr;
  for (FullAround& one : g_full_around) {
    if (one.frame == frame) around = &one;
  }
  if (!around) around = g_full_around[0].frame ? &g_full_around[1] : &g_full_around[0];
  const picture_fit::Rect& was = around->place;
  if (around->frame == frame && was.x == place.x && was.y == place.y && was.w == place.w && was.h == place.h) return;
  around->frame = frame;
  around->place = place;
  // Faster than the panel reads: only behind the whole frame.
  waited_us += rgb_full_frames::let_pass(rgb_full_frames::kWholeFrame);
  picture_fit::clear_around(frame, {g_full_width, g_full_height, g_full_width, 0}, place);
}

#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
// When the first pictures of a full screen were shown, one line for each: a
// stream that begins with a hitch shows it here.
constexpr uint8_t kStartPictures = 40;
uint16_t g_start_gaps[kStartPictures] = {};
uint8_t g_start_count = 0;
uint32_t g_start_last_ms = 0;

static void note_start_picture(uint32_t now) {
  if (g_start_count >= kStartPictures) return;
  g_start_gaps[g_start_count] = static_cast<uint16_t>(std::min<uint32_t>(now - g_start_last_ms, UINT16_MAX));
  g_start_last_ms = now;
  if (++g_start_count < kStartPictures) return;
  char line[kStartPictures * 6 + 1];
  int at = 0;
  for (const uint16_t gap : g_start_gaps) at += snprintf(line + at, sizeof(line) - at, " %u", static_cast<unsigned>(gap));
  Serial.printf("[CameraStream] Full screen, ms from picture to picture since the start:%s\n", line);
}
#endif

static bool decode_full_frame(const uint8_t* jpeg, size_t jpeg_bytes, uint16_t* frame, picture_fit::Rect& place,
                              uint32_t& waited_us) {
  const uint32_t started_us = micros();
  SoftJpegDecoder& decoder = g_full_decoder;
  jpeg_error_t error = decoder.begin(jpeg, jpeg_bytes);
  if (error == JPEG_ERR_OK && (!decoder.width || !decoder.height || decoder.width > g_full_width || decoder.height > g_full_height)) {
    if (g_full_failed == 0) {
      Serial.printf("[CameraStream] Full-screen picture %ux%u, at most %ux%u\n", static_cast<unsigned>(decoder.width),
                    static_cast<unsigned>(decoder.height), static_cast<unsigned>(g_full_width),
                    static_cast<unsigned>(g_full_height));
    }
    decoder.close();
    return false;
  }
  if (error == JPEG_ERR_OK) {
    place = full_place(decoder.width, decoder.height);
    black_around(frame, place, waited_us);
    uint16_t* const first = frame + static_cast<size_t>(place.y) * g_full_width + place.x;
    const size_t row_bytes = static_cast<size_t>(decoder.width) * sizeof(uint16_t);
    const bool straight = decoder.width == g_full_width;
    uint16_t* const out = straight ? first : full_narrow(row_bytes * decoder.height);
    // The rows of a narrower one go over faster than the panel reads, but the
    // panel is through with them by the time it is decoded.
    if (straight) waited_us += rgb_full_frames::let_pass(place.y);
    decoder.io.outbuf = reinterpret_cast<uint8_t*>(out);
    error = out ? jpeg_dec_process(decoder.handle, &decoder.io) : JPEG_ERR_NO_MEM;
    if (error == JPEG_ERR_OK && !straight) {
      waited_us += rgb_full_frames::let_pass(place.y + place.h);
      for (int32_t row = 0; row < place.h; ++row) {
        memcpy(first + static_cast<size_t>(row) * g_full_width, out + static_cast<size_t>(row) * decoder.width, row_bytes);
      }
    }
  }
  if (error != JPEG_ERR_OK) {
    if (g_full_failed == 0) {
      Serial.printf("[CameraStream] Full-screen picture not decoded: esp_new_jpeg %d\n", static_cast<int>(error));
    }
    decoder.close();
    return false;
  }
  if (!g_full_first_logged) {
    g_full_first_logged = true;
    Serial.printf(
        "[CameraStream] First full-screen picture (esp_new_jpeg into the framebuffer%s, %u bytes of its memory internal, "
        "%u in PSRAM): jpeg=%u bytes %ux%u turned %u decode=%ums int=%uKB psram=%uKB\n",
        decoder.width == g_full_width ? "" : ", row by row", static_cast<unsigned>(g_jpeg_internal_bytes),
        static_cast<unsigned>(g_jpeg_psram_bytes), static_cast<unsigned>(jpeg_bytes), static_cast<unsigned>(decoder.width),
        static_cast<unsigned>(decoder.height), static_cast<unsigned>(g_full_turn),
        static_cast<unsigned>((micros() - started_us) / 1000U),
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
  }
  return true;
}

// esp_new_jpeg asks for its tables and work buffers in internal RAM first
// (its jpeg_calloc*). On the S3 that RAM is Wi-Fi's and lwIP's (about 50 KB
// free in use, b847), so until b60 they came from PSRAM first. A picture is
// decoded through them pixel by pixel, though, while LVGL draws and the RGB
// panel scans out of that same PSRAM: 0.65 to 0.75 us a pixel, four times
// Espressif's own figure. Now they stay internal as long as kJpegReserve is
// left (about 10 KB for a stream; 81 KB were free during one, user log
// 2026-12-23), else PSRAM as before. Linked in by -Wl,--wrap for every S3
// build (firmware.yml, build-firmware-local.ps1); jpeg_free* release either
// kind with heap_caps_free.

static void* jpeg_memory(size_t size, size_t aligned) {
  void* memory = nullptr;
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) >= kJpegReserve + size) {
    memory = heap_caps_aligned_calloc(aligned, 1, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (memory) g_jpeg_internal_bytes += size;
  }
  if (!memory) {
    memory = heap_caps_aligned_calloc(aligned, 1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory) g_jpeg_psram_bytes += size;
  }
  return memory ? memory
                : heap_caps_aligned_calloc(aligned, 1, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
extern "C" void* __wrap_jpeg_calloc(size_t count, size_t size) { return jpeg_memory(count * size, 4); }
extern "C" void* __wrap_jpeg_calloc_inner(size_t size) { return jpeg_memory(size, 4); }
extern "C" void* __wrap_jpeg_calloc_align(size_t size, int aligned) {
  return jpeg_memory(size, aligned > 4 ? static_cast<size_t>(aligned) : 4);
}
extern "C" void* __wrap_jpeg_calloc_align_inner(size_t size, int aligned) {
  return __wrap_jpeg_calloc_align(size, aligned);
}
#else
static bool decode_jpeg_frame(const uint8_t* jpeg, size_t jpeg_bytes) {
  if (!jpeg || jpeg_bytes < 4 || jpeg_bytes > UINT32_MAX ||
      jpeg[0] != 0xFF || jpeg[1] != 0xD8 ||
      jpeg[jpeg_bytes - 2] != 0xFF || jpeg[jpeg_bytes - 1] != 0xD9) {
    Serial.printf("[CameraStream] Invalid JPEG frame: %u bytes\n",
                  static_cast<unsigned>(jpeg_bytes));
    set_status(camera_text().camera_invalid_response, true);
    return false;
  }

  jpeg_decode_picture_info_t picture_info{};
  esp_err_t result = jpeg_decoder_get_info(
      jpeg, static_cast<uint32_t>(jpeg_bytes), &picture_info);
  if (result != ESP_OK ||
      picture_info.width != g_frame_w || picture_info.height != g_frame_h) {
    Serial.printf(
        "[CameraStream] Invalid JPEG format: decode=%s size=%ux%u\n",
        esp_err_to_name(result),
        static_cast<unsigned>(picture_info.width),
        static_cast<unsigned>(picture_info.height));
    set_status(camera_text().camera_invalid_response, true);
    return false;
  }

  if (!ensure_jpeg_decoder()) return false;
  const int8_t index = acquire_write_buffer();
  if (index < 0) {
    ++g_no_write_buffer_drops;
    return true;
  }

  jpeg_decode_cfg_t decode_config{};
  decode_config.output_format = JPEG_DECODE_OUT_FORMAT_RGB565;
#if CAMERA_STREAM_DIRECT
  // RGB order produces the byte layout represented by
  // LV_COLOR_FORMAT_RGB565_SWAPPED on the little-endian P4.
  decode_config.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
#else
  // BGR order is the decoder's little-endian RGB565, LVGL's own (jpeg_types.h).
  decode_config.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;
#endif
  decode_config.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;

  const uint32_t decode_started_ms = millis();
  uint32_t decoded_bytes = 0;
  // What the decoder writes for this frame (16-pixel steps both ways).
  const size_t frame_bytes = static_cast<size_t>(frame_stride()) * ((g_frame_h + 15U) & ~15U) * sizeof(uint16_t);
  {
    // JPEG and display PPA share the 2D-DMA pool. Skipping a frame on
    // timeout is safe; decoding concurrently is not.
    const uint32_t wait_started_us = micros();
    Dma2dArbiterGuard dma2d_guard(500);
    if (!dma2d_guard.locked()) {
      release_write_buffer(index);
      Serial.println("[CameraStream] JPEG skipped: 2D DMA busy");
      return true;
    }
    const uint32_t process_started_us = micros();
    result = jpeg_decoder_process(
        g_jpeg_decoder,
        &decode_config,
        jpeg,
        static_cast<uint32_t>(jpeg_bytes),
        reinterpret_cast<uint8_t*>(g_pixels[index]),
        static_cast<uint32_t>(g_pixel_bytes),
        &decoded_bytes);
    note_decode(micros() - process_started_us, process_started_us - wait_started_us, jpeg_bytes);
    if (result != ESP_OK || decoded_bytes < frame_bytes) {
      // Discard a potentially wedged decoder while the DMA arbiter is still
      // held. The next popup/frame creates a clean engine.
      jpeg_del_decoder_engine(g_jpeg_decoder);
      g_jpeg_decoder = nullptr;
    }
  }

  if (result != ESP_OK || decoded_bytes < frame_bytes) {
    release_write_buffer(index);
    Serial.printf(
        "[CameraStream] JPEG decode failed: %s bytes=%u/%u\n",
        esp_err_to_name(result),
        static_cast<unsigned>(decoded_bytes),
        static_cast<unsigned>(frame_bytes));
    set_status(camera_text().camera_decoder_error, true);
    return false;
  }

  apply_rounded_frame_corners(g_pixels[index]);
  publish_write_buffer(index);
  ++g_worker_frame_count;
  if (g_worker_frame_count == 1) {
    Serial.printf(
        "[CameraStream] First image decoded: jpeg=%u bytes decode=%ums "
        "int=%uKB largest=%uKB psram=%uKB\n",
        static_cast<unsigned>(jpeg_bytes),
        static_cast<unsigned>(millis() - decode_started_ms),
        static_cast<unsigned>(
            heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
        static_cast<unsigned>(
            heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024U),
        static_cast<unsigned>(
            heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
    set_status(camera_text().camera_ready);
  }
  return true;
}
#endif

// Kept out of the binary for reference while the bridge/firmware transition
// is tested. The acknowledged TCP protocol below replaces HTTP chunking.
#if 0
// Receives the HomeTiles record stream after HttpChunkedBodyDecoder has
// removed HTTP/1.1 chunk framing. Each record is a big-endian uint32 length
// followed by exactly one complete JPEG frame.
class JpegRecordStream final : public Stream {
 public:
  explicit JpegRecordStream(uint8_t* input)
      : input_(input),
        last_fps_ms_(millis()) {}

  size_t write(uint8_t value) override {
    return write(&value, 1);
  }

  size_t write(const uint8_t* data, size_t len) override {
    if (!data || len == 0) return 0;
    if (g_stop_requested || failed_) return 0;
    const size_t accepted = len;

    while (len > 0 && !failed_ && !g_stop_requested) {
      if (length_bytes_ < sizeof(length_header_)) {
        const size_t take =
            std::min(len, sizeof(length_header_) - length_bytes_);
        memcpy(length_header_ + length_bytes_, data, take);
        length_bytes_ += take;
        data += take;
        len -= take;
        if (length_bytes_ < sizeof(length_header_)) continue;

        expected_bytes_ =
            (static_cast<size_t>(length_header_[0]) << 24) |
            (static_cast<size_t>(length_header_[1]) << 16) |
            (static_cast<size_t>(length_header_[2]) << 8) |
            static_cast<size_t>(length_header_[3]);
        buffered_ = 0;
        if (expected_bytes_ == 0) {
          length_bytes_ = 0;
          if (!received_flush_record_) {
            received_flush_record_ = true;
            Serial.println("[CameraStream] Bridge flush record received");
          }
          continue;
        }
        if (expected_bytes_ > kMaxJpegBytes) {
          Serial.printf(
              "[CameraStream] JPEG frame too large: %u > %u bytes\n",
              static_cast<unsigned>(expected_bytes_),
              static_cast<unsigned>(kMaxJpegBytes));
          set_status(camera_text().camera_input_buffer_full, true);
          failed_ = true;
          break;
        }
      }

      const size_t take =
          std::min(len, expected_bytes_ - buffered_);
      memcpy(input_ + buffered_, data, take);
      buffered_ += take;
      data += take;
      len -= take;
      if (buffered_ < expected_bytes_) continue;

      if (!received_first_frame_) {
        received_first_frame_ = true;
        Serial.printf(
            "[CameraStream] First complete JPEG frame: %u bytes "
            "int=%uKB largest=%uKB psram=%uKB\n",
            static_cast<unsigned>(expected_bytes_),
            static_cast<unsigned>(
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
            static_cast<unsigned>(
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) /
                1024U),
            static_cast<unsigned>(
                heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
      }

      const uint32_t frames_before = g_worker_frame_count;
      if (!decode_jpeg_frame(input_, expected_bytes_)) {
        failed_ = true;
        break;
      }
      frame_count_ += g_worker_frame_count - frames_before;
      length_bytes_ = 0;
      expected_bytes_ = 0;
      buffered_ = 0;

      const uint32_t now = millis();
      if (now - last_fps_ms_ >= 2000) {
        const float fps =
            static_cast<float>(frame_count_) * 1000.0f /
            static_cast<float>(now - last_fps_ms_);
        Serial.printf("[CameraStream] Decode: %.1f FPS\n", fps);
        frame_count_ = 0;
        last_fps_ms_ = now;
      }
      taskYIELD();
    }
    return failed_ ? 0 : accepted;
  }

  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}

 private:
  uint8_t* input_;
  uint8_t length_header_[4] = {};
  size_t length_bytes_ = 0;
  size_t expected_bytes_ = 0;
  size_t buffered_ = 0;
  uint32_t frame_count_ = 0;
  uint32_t last_fps_ms_ = 0;
  bool received_flush_record_ = false;
  bool received_first_frame_ = false;
  bool failed_ = false;
};

class HttpChunkedBodyDecoder {
 public:
  bool feed(const uint8_t* raw, size_t len, JpegRecordStream& output) {
    size_t offset = 0;
    while (offset < len && state_ != State::Done) {
      switch (state_) {
        case State::SizeLine: {
          const char ch = static_cast<char>(raw[offset++]);
          if (ch == '\n') {
            if (!parse_size_line()) return fail("invalid chunk size");
            size_line_len_ = 0;
            state_ = chunk_remaining_ == 0 ? State::Done : State::Data;
          } else if (ch != '\r') {
            if (size_line_len_ + 1 >= sizeof(size_line_)) {
              return fail("chunk size line too long");
            }
            size_line_[size_line_len_++] = ch;
          }
          break;
        }
        case State::Data: {
          const size_t take =
              std::min(chunk_remaining_, len - offset);
          if (output.write(raw + offset, take) != take) return false;
          offset += take;
          chunk_remaining_ -= take;
          if (chunk_remaining_ == 0) state_ = State::DataCr;
          break;
        }
        case State::DataCr:
          if (raw[offset++] != '\r') {
            return fail("missing CR after chunk");
          }
          state_ = State::DataLf;
          break;
        case State::DataLf:
          if (raw[offset++] != '\n') {
            return fail("missing LF after chunk");
          }
          state_ = State::SizeLine;
          break;
        case State::Done:
          break;
      }
    }
    return state_ != State::Done;
  }

 private:
  enum class State : uint8_t {
    SizeLine,
    Data,
    DataCr,
    DataLf,
    Done,
  };

  bool parse_size_line() {
    size_t index = 0;
    while (index < size_line_len_ &&
           (size_line_[index] == ' ' || size_line_[index] == '\t')) {
      ++index;
    }
    uint32_t value = 0;
    bool have_digit = false;
    for (; index < size_line_len_; ++index) {
      const char ch = size_line_[index];
      if (ch == ';' || ch == ' ' || ch == '\t') break;
      uint8_t digit = 0;
      if (ch >= '0' && ch <= '9') {
        digit = static_cast<uint8_t>(ch - '0');
      } else if (ch >= 'a' && ch <= 'f') {
        digit = static_cast<uint8_t>(ch - 'a' + 10);
      } else if (ch >= 'A' && ch <= 'F') {
        digit = static_cast<uint8_t>(ch - 'A' + 10);
      } else {
        return false;
      }
      if (value > (UINT32_MAX - digit) / 16U) return false;
      value = value * 16U + digit;
      have_digit = true;
    }
    if (!have_digit) return false;
    chunk_remaining_ = value;
    return true;
  }

  bool fail(const char* reason) {
    Serial.printf("[CameraStream] HTTP chunk error: %s\n", reason);
    set_status(camera_text().camera_connection_ended, true);
    state_ = State::Done;
    return false;
  }

  State state_ = State::SizeLine;
  char size_line_[32] = {};
  size_t size_line_len_ = 0;
  size_t chunk_remaining_ = 0;
};
#endif

struct CameraEndpoint {
  char host[128] = {};
  char token[128] = {};
  uint16_t port = 0;
};

static bool parse_camera_url(const char* url, CameraEndpoint& endpoint) {
  if (!url ||
      strncmp(url, kCameraScheme, sizeof(kCameraScheme) - 1) != 0) {
    return false;
  }
  const char* authority = url + sizeof(kCameraScheme) - 1;
  const char* path = strchr(authority, '/');
  const char* authority_end = path ? path : authority + strlen(authority);
  if (authority == authority_end ||
      memchr(authority, '@', authority_end - authority)) {
    return false;
  }

  const char* host_begin = authority;
  const char* host_end = authority_end;
  const char* port_begin = nullptr;
  if (*host_begin == '[') {
    ++host_begin;
    host_end = static_cast<const char*>(
        memchr(host_begin, ']', authority_end - host_begin));
    if (!host_end) return false;
    const char* after_bracket = host_end + 1;
    if (after_bracket < authority_end) {
      if (*after_bracket != ':') return false;
      port_begin = after_bracket + 1;
    }
  } else {
    const char* colon = static_cast<const char*>(
        memchr(authority, ':', authority_end - authority));
    if (colon) {
      host_end = colon;
      port_begin = colon + 1;
    }
  }

  const size_t host_len = static_cast<size_t>(host_end - host_begin);
  if (host_len == 0 || host_len >= sizeof(endpoint.host)) return false;
  memcpy(endpoint.host, host_begin, host_len);
  endpoint.host[host_len] = '\0';

  if (port_begin) {
    if (port_begin >= authority_end) return false;
    char port_text[8] = {};
    const size_t port_len =
        static_cast<size_t>(authority_end - port_begin);
    if (port_len == 0 || port_len >= sizeof(port_text)) return false;
    memcpy(port_text, port_begin, port_len);
    char* port_end = nullptr;
    const unsigned long parsed = strtoul(port_text, &port_end, 10);
    if (!port_end || *port_end || parsed == 0 || parsed > UINT16_MAX) {
      return false;
    }
    endpoint.port = static_cast<uint16_t>(parsed);
  }

  if (!path || path[0] != '/' || path[1] == '\0') return false;
  const char* token = path + 1;
  if (strchr(token, '/') || strchr(token, '?') || strchr(token, '#') ||
      strlen(token) >= sizeof(endpoint.token)) {
    return false;
  }
  snprintf(endpoint.token, sizeof(endpoint.token), "%s", token);
  return true;
}

static bool camera_stop_requested(void*) { return g_stop_requested; }

// A copy for the popup's next opening: never per frame, the worker allocates and
// copies outside the lock.
static void keep_jpeg_copy(const uint8_t* jpeg, size_t jpeg_bytes) {
  if (!g_keep_jpeg || jpeg_bytes > kKeepMaxBytes) return;
  const uint32_t now = millis();
  if (g_keep_copied && now - g_keep_copied_ms < kKeepEveryMs) return;
  uint8_t* copy = static_cast<uint8_t*>(heap_caps_malloc(jpeg_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!copy) return;
  memcpy(copy, jpeg, jpeg_bytes);
  g_keep_copied = true;
  g_keep_copied_ms = now;
  portENTER_CRITICAL(&g_state_mux);
  uint8_t* previous = g_kept_jpeg;
  g_kept_jpeg = copy;
  g_kept_bytes = jpeg_bytes;
  portEXIT_CRITICAL(&g_state_mux);
  free(previous);
}

static bool decode_and_keep(const uint8_t* jpeg, size_t jpeg_bytes) {
  const bool shown = decode_jpeg_frame(jpeg, jpeg_bytes);
  if (shown) keep_jpeg_copy(jpeg, jpeg_bytes);
  return shown;
}

#if !CAMERA_STREAM_HW_JPEG
// Decodes one picture while the camera task receives the next.
camera_sync::PictureBeside g_picture_beside;
static bool stream_stop_requested() { return g_stop_requested; }
#endif

static bool present_frame(bool full, const uint8_t* jpeg, size_t jpeg_bytes) {
  if (full) return queue_full_frame(jpeg, jpeg_bytes);
#if !CAMERA_STREAM_HW_JPEG
  if (g_picture_beside.running()) return g_picture_beside.give(jpeg, jpeg_bytes, stream_stop_requested);
#endif
  return decode_and_keep(jpeg, jpeg_bytes);
}

static int connect_camera_socket(const CameraEndpoint& endpoint) {
  tcp_ack::ConnectOptions options;
  options.log_prefix = "[CameraStream]";
  options.receive_buffer_bytes = kCameraReceiveBufferBytes;
  options.connect_timeout_ms = kCameraConnectTimeoutMs;
  options.poll_timeout_ms = kSocketPollTimeoutMs;
  // No stop callback: one select() over the whole connect timeout, as before.
  return tcp_ack::connectTo(endpoint.host, endpoint.port, options);
}

static bool socket_send_all(int fd, const void* source, size_t bytes) {
  return tcp_ack::sendAll(fd, source, bytes, camera_stop_requested, nullptr);
}

using tcp_ack::SocketReadResult;

static SocketReadResult socket_receive_exact(int fd,
                                             void* destination,
                                             size_t bytes,
                                             uint32_t* first_bytes_us = nullptr) {
  return tcp_ack::receiveExact(fd, destination, bytes, camera_stop_requested,
                               nullptr, 0, first_bytes_us);
}

static uint16_t read_be16(const uint8_t* data) {
  return tcp_ack::readBe16(data);
}

static uint32_t read_be32(const uint8_t* data) {
  return tcp_ack::readBe32(data);
}

static void write_be32(uint8_t* data, uint32_t value) {
  tcp_ack::writeBe32(data, value);
}

#if 0
static size_t find_http_header_end(const char* data, size_t bytes) {
  if (!data || bytes < 4) return SIZE_MAX;
  for (size_t i = 0; i + 3 < bytes; ++i) {
    if (data[i] == '\r' && data[i + 1] == '\n' &&
        data[i + 2] == '\r' && data[i + 3] == '\n') {
      return i;
    }
  }
  return SIZE_MAX;
}

static bool read_http_header_value(const char* header,
                                   const char* name,
                                   char* output,
                                   size_t output_bytes) {
  if (!header || !name || !output || output_bytes == 0) return false;
  const size_t name_len = strlen(name);
  const char* line = strstr(header, "\r\n");
  if (!line) return false;
  line += 2;
  while (*line) {
    const char* line_end = strstr(line, "\r\n");
    if (!line_end) line_end = line + strlen(line);
    const char* colon = static_cast<const char*>(
        memchr(line, ':', static_cast<size_t>(line_end - line)));
    if (colon && static_cast<size_t>(colon - line) == name_len &&
        strncasecmp(line, name, name_len) == 0) {
      const char* value = colon + 1;
      while (value < line_end && (*value == ' ' || *value == '\t')) ++value;
      while (line_end > value &&
             (line_end[-1] == ' ' || line_end[-1] == '\t')) {
        --line_end;
      }
      const size_t value_len = static_cast<size_t>(line_end - value);
      if (value_len >= output_bytes) return false;
      memcpy(output, value, value_len);
      output[value_len] = '\0';
      return true;
    }
    if (!*line_end) break;
    line = line_end + 2;
  }
  return false;
}
#endif

static void finish_camera_task(int socket_fd, uint8_t* input) {
  Serial.printf(
      "[CameraStream] Task end: stop=%s frames=%u int=%uKB "
      "largest=%uKB psram=%uKB\n",
      g_stop_requested ? "yes" : "no",
      static_cast<unsigned>(g_worker_frame_count),
      static_cast<unsigned>(
          heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
      static_cast<unsigned>(
          heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024U),
      static_cast<unsigned>(
          heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
  free(input);
  if (socket_fd >= 0) {
    shutdown(socket_fd, SHUT_RDWR);
    close(socket_fd);
  }
}

#if 0
static void run_camera_task_http_legacy() {
  set_status(camera_text().camera_http_connecting);
  const String url = g_url;
  HttpEndpoint endpoint;
  if (!parse_http_url(url.c_str(), endpoint)) {
    Serial.println(
        "[CameraStream] Rejected: camera transport must use local HTTP");
    set_status(camera_text().camera_invalid_response, true);
    return;
  }

  Serial.printf(
      "[CameraStream] Start: transport=bounded-tcp-http url_len=%u "
      "int=%uKB largest=%uKB psram=%uKB\n",
      static_cast<unsigned>(url.length()),
      static_cast<unsigned>(
          heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
      static_cast<unsigned>(
          heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024U),
      static_cast<unsigned>(
          heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
  const uint32_t get_started_ms = millis();
  int socket_fd = connect_http_socket(endpoint);
  if (socket_fd < 0) {
    Serial.printf("[CameraStream] HTTP connection failed: errno=%d\n",
                  errno);
    set_status(camera_text().camera_url_open_failed, true);
    return;
  }

  char request[512] = {};
  const int request_bytes = snprintf(
      request, sizeof(request),
      "GET %s HTTP/1.1\r\nHost: %s:%u\r\n"
      "Accept: application/x-hometiles-jpeg-stream\r\n"
      "Connection: close\r\nUser-Agent: HomeTiles-P4/1\r\n\r\n",
      endpoint.path, endpoint.host, static_cast<unsigned>(endpoint.port));
  if (request_bytes <= 0 ||
      static_cast<size_t>(request_bytes) >= sizeof(request) ||
      !socket_send_all(socket_fd, request,
                       static_cast<size_t>(request_bytes))) {
    Serial.printf("[CameraStream] HTTP GET send failed: errno=%d\n",
                  errno);
    set_status(camera_text().camera_url_open_failed, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }

  char header[kHttpHeaderBytes] = {};
  size_t header_bytes = 0;
  size_t header_marker = SIZE_MAX;
  uint8_t raw[2048];
  while (!g_stop_requested &&
         static_cast<uint32_t>(millis() - get_started_ms) <
             kHttpHeaderTimeoutMs) {
    const int received = recv(socket_fd, raw, sizeof(raw), 0);
    if (received > 0) {
      if (header_bytes + static_cast<size_t>(received) >
          sizeof(header) - 1) {
        break;
      }
      memcpy(header + header_bytes, raw, static_cast<size_t>(received));
      header_bytes += static_cast<size_t>(received);
      header_marker = find_http_header_end(header, header_bytes);
      if (header_marker != SIZE_MAX) break;
      continue;
    }
    if (received == 0) break;
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
    break;
  }
  if (header_marker == SIZE_MAX) {
    Serial.printf("[CameraStream] HTTP header incomplete: %u bytes\n",
                  static_cast<unsigned>(header_bytes));
    set_status(camera_text().camera_url_open_failed, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }

  header[header_marker] = '\0';
  int code = 0;
  if (sscanf(header, "HTTP/%*u.%*u %d", &code) != 1) code = -1;
  Serial.printf("[CameraStream] HTTP GET=%d after %ums\n", code,
                static_cast<unsigned>(millis() - get_started_ms));
  if (code != 200) {
    char message[64];
    snprintf(message, sizeof(message), camera_text().camera_http_error_fmt,
             code);
    set_status(message, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }

  char transfer_encoding[32] = {};
  char framing[32] = {};
  read_http_header_value(header, "Transfer-Encoding", transfer_encoding,
                         sizeof(transfer_encoding));
  read_http_header_value(header, "X-HomeTiles-Framing", framing,
                         sizeof(framing));
  const bool chunked = strcasecmp(transfer_encoding, "chunked") == 0;
  // lwIP treats SO_RCVBUF only as a socket hint for TCP; the SDK-wide TCP
  // window remains independent. ESP-Hosted transport blocks therefore live
  // in DMA-capable PSRAM instead of relying on this value as a RAM limit.
  Serial.printf("[CameraStream] HTTP RX buffer hint: %d bytes\n",
                kHttpReceiveBufferBytes);
  Serial.printf("[CameraStream] HTTP transfer: %s\n",
                chunked ? "chunked" : "identity");
  Serial.printf("[CameraStream] JPEG framing: %s\n", framing);
  if (strcasecmp(framing, kJpegFraming) != 0) {
    Serial.println("[CameraStream] Bridge did not provide JPEG framing");
    set_status(camera_text().camera_invalid_response, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }

  uint8_t* input = static_cast<uint8_t*>(heap_caps_aligned_alloc(
      64, kMaxJpegBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!input) {
    Serial.printf("[CameraStream] JPEG input buffer (%u bytes) missing\n",
                  static_cast<unsigned>(kMaxJpegBytes));
    set_status(camera_text().camera_input_memory_failed, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }

  set_status(camera_text().camera_buffering);
  JpegRecordStream jpeg_stream(input);
  HttpChunkedBodyDecoder chunk_decoder;
  bool stream_ok = true;
  uint32_t low_dma_headroom_since_ms = 0;
  const size_t body_offset = header_marker + 4;
  if (body_offset < header_bytes) {
    const uint8_t* body =
        reinterpret_cast<const uint8_t*>(header) + body_offset;
    const size_t body_bytes = header_bytes - body_offset;
    stream_ok = chunked
        ? chunk_decoder.feed(body, body_bytes, jpeg_stream)
        : jpeg_stream.write(body, body_bytes) == body_bytes;
  }
  while (!g_stop_requested && stream_ok) {
    const size_t dma_free = heap_caps_get_free_size(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    const size_t mqtt_dma_reserve = networkManager.mqttDmaReserveBytes();
    const size_t dma_headroom = dma_free + mqtt_dma_reserve;
    if (dma_headroom < kMinCameraDmaHeadroomBytes) {
      const uint32_t now = millis();
      if (low_dma_headroom_since_ms == 0) {
        low_dma_headroom_since_ms = now ? now : 1;
      } else if (
          static_cast<uint32_t>(now - low_dma_headroom_since_ms) >=
          kDmaHeadroomGraceMs) {
        Serial.printf(
            "[CameraStream] Safety stop: DMA free=%u KB reserve=%u KB "
            "headroom=%u KB for %u ms; MQTT/Wi-Fi remain active\n",
            static_cast<unsigned>(dma_free / 1024U),
            static_cast<unsigned>(mqtt_dma_reserve / 1024U),
            static_cast<unsigned>(dma_headroom / 1024U),
            static_cast<unsigned>(now - low_dma_headroom_since_ms));
        set_status(camera_text().camera_connection_ended, true);
        stream_ok = false;
        break;
      }
    } else {
      low_dma_headroom_since_ms = 0;
    }
    const int received = recv(socket_fd, raw, sizeof(raw), 0);
    if (received == 0) break;
    if (received < 0) {
      if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
        stream_ok = false;
        Serial.printf("[CameraStream] TCP receive error: errno=%d\n", errno);
        break;
      }
      taskYIELD();
      continue;
    }
    if (chunked) {
      if (!chunk_decoder.feed(raw, static_cast<size_t>(received),
                              jpeg_stream)) {
        stream_ok = false;
        break;
      }
    } else if (jpeg_stream.write(
                   raw, static_cast<size_t>(received)) !=
               static_cast<size_t>(received)) {
      stream_ok = false;
      break;
    }
  }
  Serial.printf("[CameraStream] HTTP stream ended: ok=%s\n",
                stream_ok ? "yes" : "no");

  if (g_stop_requested) {
    set_status(camera_text().camera_stream_stopped);
  } else {
    bool had_error = false;
    portENTER_CRITICAL(&g_state_mux);
    had_error = g_status_error;
    portEXIT_CRITICAL(&g_state_mux);
    if (!had_error) set_status(camera_text().camera_connection_ended, true);
  }
  finish_camera_task(socket_fd, input);
}
#endif

static void run_camera_task() {
  // The full screen queues each JPEG: the UI's loop decodes it into the
  // framebuffer.
  const bool full = g_full_mode;
  set_status(camera_text().camera_http_connecting);
  const String url = g_url;
  CameraEndpoint endpoint;
  if (!parse_camera_url(url.c_str(), endpoint)) {
    Serial.println(
        "[CameraStream] Rejected: camera transport must use tcp-ack-v1");
    set_status(camera_text().camera_invalid_response, true);
    return;
  }

  Serial.printf(
      "[CameraStream] Start: transport=tcp-ack-v1 url_len=%u "
      "int=%uKB largest=%uKB psram=%uKB\n",
      static_cast<unsigned>(url.length()),
      static_cast<unsigned>(
          heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
      static_cast<unsigned>(
          heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024U),
      static_cast<unsigned>(
          heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));

  const uint32_t connect_started_ms = millis();
  int socket_fd = connect_camera_socket(endpoint);
  if (socket_fd < 0) {
    Serial.printf("[CameraStream] TCP connection failed: errno=%d\n",
                  errno);
    set_status(camera_text().camera_url_open_failed, true);
    return;
  }

  char request[192] = {};
  const int request_bytes = snprintf(
      request, sizeof(request), "%s%s\n",
      kCameraRequestPrefix, endpoint.token);
  if (request_bytes <= 0 ||
      static_cast<size_t>(request_bytes) >= sizeof(request) ||
      !socket_send_all(socket_fd, request,
                       static_cast<size_t>(request_bytes))) {
    Serial.printf("[CameraStream] TCP handshake failed: errno=%d\n",
                  errno);
    set_status(camera_text().camera_url_open_failed, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }

  uint8_t hello[kCameraHelloBytes] = {};
  const SocketReadResult hello_result =
      socket_receive_exact(socket_fd, hello, sizeof(hello));
  const uint16_t hello_status = read_be16(hello + 4);
  const uint16_t chunk_bytes = read_be16(hello + 6);
  if (hello_result != SocketReadResult::Ok ||
      memcmp(hello, kCameraHelloMagic, sizeof(kCameraHelloMagic)) != 0 ||
      hello_status != 0 ||
      chunk_bytes == 0 ||
      chunk_bytes > kCameraMaxChunkBytes) {
    Serial.printf(
        "[CameraStream] Invalid TCP handshake: result=%u status=%u "
        "chunk=%u\n",
        static_cast<unsigned>(hello_result),
        static_cast<unsigned>(hello_status),
        static_cast<unsigned>(chunk_bytes));
    set_status(camera_text().camera_invalid_response, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }
  Serial.printf(
      "[CameraStream] TCP ACK connected after %ums, block=%u bytes\n",
      static_cast<unsigned>(millis() - connect_started_ms),
      static_cast<unsigned>(chunk_bytes));
  g_connected_after_ms = millis() - g_started_ms;

  uint8_t* input = static_cast<uint8_t*>(heap_caps_aligned_alloc(
      64, kMaxJpegBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!input) {
    Serial.printf("[CameraStream] JPEG input buffer (%u bytes) missing\n",
                  static_cast<unsigned>(kMaxJpegBytes));
    set_status(camera_text().camera_input_memory_failed, true);
    finish_camera_task(socket_fd, nullptr);
    return;
  }

  set_status(camera_text().camera_buffering);
  bool stream_ok = true;
  bool received_first_frame = false;
  uint32_t frames_logged = g_worker_frame_count;
  uint32_t last_fps_ms = millis();
  // What the 2 s line names beside the rate: where each frame's time went.
  camera_sync::StreamMeter meter;
  uint32_t meter_started_us = micros();
  tcp_ack::DmaHeadroomGuard dma_guard(kMinCameraDmaHeadroomBytes,
                                      kDmaHeadroomGraceMs);
  uint32_t last_data_ms = millis();
  uint32_t gap_logged_ms = 0;
  uint32_t gaps_not_logged = 0;
  // Lip sync with a camera's sound (frame_delay_line.h): the ring is taken
  // from PSRAM once the speaker reports a delay and freed with the stream.
  camera_sync::FrameDelayLine delay_line;
  uint8_t* delay_memory = nullptr;
  bool delay_unavailable = false;
  uint32_t sync_skipped = 0;
  uint32_t sync_log_ms = 0;
  // Shows every held frame that is due, oldest first.
  auto present_due_frames = [&]() -> bool {
    camera_sync::DelayedFrame frame;
    while (delay_line.takeDue(millis(), &frame, &sync_skipped)) {
      if (!present_frame(full, delay_memory + frame.offset, frame.length)) return false;
    }
    return true;
  };

  // Receives exactly `bytes`. A wait of kDataGapLogMs or more is logged once
  // the bytes arrived; shorter waits log nothing.
  auto receive_data = [&](void* destination, size_t bytes, bool inside_frame) {
    const uint32_t started_ms = millis();
    const uint32_t started_us = micros();
    uint32_t first_us = started_us;
    const SocketReadResult result =
        socket_receive_exact(socket_fd, destination, bytes, &first_us);
    if (result != SocketReadResult::Ok) return result;
    meter.read(inside_frame, first_us - started_us, micros() - started_us);
    const uint32_t now = millis();
    const uint32_t waited_ms = now - started_ms;
    last_data_ms = now;
    if (waited_ms < kDataGapLogMs) return result;
    if (gap_logged_ms != 0 && now - gap_logged_ms < kDataGapLogIntervalMs) {
      ++gaps_not_logged;
      return result;
    }
    Serial.printf(
        "[CameraStream] No data for %u ms (%u more gaps since the last line)\n",
        static_cast<unsigned>(waited_ms),
        static_cast<unsigned>(gaps_not_logged));
    gap_logged_ms = now;
    gaps_not_logged = 0;
    return result;
  };

  auto dma_headroom_available = [&]() -> bool {
    const size_t dma_free = heap_caps_get_free_size(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    const size_t mqtt_dma_reserve = networkManager.mqttDmaReserveBytes();
    const size_t dma_headroom = dma_free + mqtt_dma_reserve;
    const uint32_t now = millis();
    if (dma_guard.check(dma_headroom, now) !=
        tcp_ack::DmaHeadroomGuard::Result::Exhausted) {
      return true;
    }

    g_transport_failed = !g_stop_requested;
    Serial.printf(
        "[CameraStream] Safety stop: DMA free=%u KB reserve=%u KB "
        "headroom=%u KB for %u ms; MQTT/Wi-Fi remain active\n",
        static_cast<unsigned>(dma_free / 1024U),
        static_cast<unsigned>(mqtt_dma_reserve / 1024U),
        static_cast<unsigned>(dma_headroom / 1024U),
        static_cast<unsigned>(dma_guard.lowForMs(now)));
    set_status(camera_text().camera_connection_ended, true);
    return false;
  };

#if !CAMERA_STREAM_HW_JPEG
  // Its stack as large as the camera task's, which decoded until b61.
  if (!full && !g_picture_beside.start("cameraDecode", kCameraTaskStackBytes, kCameraTaskPriority,
                                       xPortGetCoreID(), decode_and_keep)) {
    Serial.println("[CameraStream] No task for the decoder: pictures one after another");
  }
#endif
  // Who has this core while the stream runs, for the 2 s lines.
  CoreShare core_share;
#if !CAMERA_STREAM_HW_JPEG
  if (!full) core_share.add("decode", g_picture_beside.task());
#endif
  core_share.add("receive", xTaskGetCurrentTaskHandle());
  core_share.addByName("network", "mqttWorker");
  core_share.add("idle", xTaskGetIdleTaskHandleForCore(xPortGetCoreID()));
  core_share.addByName("wifi", "wifi");
  core_share.addByName("sdio", "sdio_read");
  core_share.addByName("tcpip", "tcpip");

  while (!g_stop_requested && stream_ok) {
    if (!dma_headroom_available()) {
      stream_ok = false;
      break;
    }

    if (const uint32_t pause_ms = g_debug_pause_ms) {
      // Test builds only: nothing is read or acknowledged, so the Bridge
      // waits for this panel exactly as during a Wi-Fi stall.
      g_debug_pause_ms = 0;
      Serial.printf("[CameraStream] Debug pause: no reads for %u ms\n",
                    static_cast<unsigned>(pause_ms));
      const uint32_t paused_at = millis();
      while (!g_stop_requested && millis() - paused_at < pause_ms) {
        vTaskDelay(pdMS_TO_TICKS(50));
      }
      Serial.println("[CameraStream] Debug pause over, reading again");
      if (g_stop_requested) break;
    }

    // Lip sync: a held frame goes out when it is due, not only when the next
    // one arrives, so the socket is waited on only until then.
    if (!delay_line.empty()) {
      stream_ok = present_due_frames();
      if (!stream_ok) break;
      uint32_t due_ms = 0;
      if (delay_line.nextDue(&due_ms)) {
        const int32_t wait_ms = static_cast<int32_t>(due_ms - millis());
        if (wait_ms > 0) {
          const uint32_t waiting_us = micros();
          const bool readable = tcp_ack::waitReadable(socket_fd, static_cast<uint32_t>(wait_ms));
          meter.waitedBefore(micros() - waiting_us);
          if (!readable) continue;
        }
      }
    }

    uint8_t header[kCameraFrameHeaderBytes] = {};
    const SocketReadResult header_result =
        receive_data(header, sizeof(header), false);
    if (header_result != SocketReadResult::Ok) {
      if (header_result == SocketReadResult::Error) {
        g_transport_failed = !g_stop_requested;
        Serial.printf("[CameraStream] TCP receive error: errno=%d\n", errno);
      }
      stream_ok = header_result == SocketReadResult::Stopped;
      break;
    }
    if (memcmp(header, kCameraFrameMagic,
               sizeof(kCameraFrameMagic)) != 0) {
      Serial.println("[CameraStream] Invalid TCP message identifier");
      set_status(camera_text().camera_invalid_response, true);
      stream_ok = false;
      break;
    }

    const uint8_t message_type = header[4];
    const uint32_t sequence = read_be32(header + 8);
    const uint32_t jpeg_bytes = read_be32(header + 12);
    if (message_type == kCameraMessageFlush) {
      if (jpeg_bytes != 0) {
        set_status(camera_text().camera_invalid_response, true);
        stream_ok = false;
        break;
      }
      Serial.println("[CameraStream] Bridge flush message received");
      continue;
    }
    if (message_type == kCameraMessageEnd) {
      break;
    }
    if (message_type != kCameraMessageFrame ||
        jpeg_bytes == 0 ||
        jpeg_bytes > kMaxJpegBytes) {
      Serial.printf(
          "[CameraStream] Invalid TCP image header: type=%u bytes=%u\n",
          static_cast<unsigned>(message_type),
          static_cast<unsigned>(jpeg_bytes));
      set_status(
          jpeg_bytes > kMaxJpegBytes
              ? camera_text().camera_input_buffer_full
              : camera_text().camera_invalid_response,
          true);
      stream_ok = false;
      break;
    }

    if (!received_first_frame) g_first_bytes_after_ms = millis() - g_started_ms;
    size_t received_bytes = 0;
    while (received_bytes < jpeg_bytes &&
           !g_stop_requested && stream_ok) {
      if (!dma_headroom_available()) {
        stream_ok = false;
        break;
      }
      const size_t receive_now = std::min(
          static_cast<size_t>(chunk_bytes),
          static_cast<size_t>(jpeg_bytes) - received_bytes);
      const SocketReadResult chunk_result =
          receive_data(input + received_bytes, receive_now, true);
      if (chunk_result != SocketReadResult::Ok) {
        if (chunk_result == SocketReadResult::Error) {
          g_transport_failed = !g_stop_requested;
          Serial.printf(
              "[CameraStream] TCP block error: errno=%d offset=%u\n",
              errno, static_cast<unsigned>(received_bytes));
        }
        stream_ok = false;
        break;
      }
      received_bytes += receive_now;

      uint8_t ack[kCameraAckBytes] = {};
      memcpy(ack, kCameraAckMagic, sizeof(kCameraAckMagic));
      write_be32(ack + 4, sequence);
      write_be32(ack + 8, static_cast<uint32_t>(received_bytes));
      if (!socket_send_all(socket_fd, ack, sizeof(ack))) {
        g_transport_failed = !g_stop_requested;
        Serial.printf("[CameraStream] TCP ACK send failed: errno=%d\n",
                      errno);
        stream_ok = false;
        break;
      }

      // Camera and MQTT share the second P4 core. After every acknowledged
      // 8 KB block, give the equal-priority MQTT worker a scheduling point
      // so its socket stays active even under continuous camera traffic.
      taskYIELD();
    }
    if (!stream_ok || g_stop_requested) break;
    meter.frame();

    if (!received_first_frame) {
      received_first_frame = true;
      g_first_read_after_ms = millis() - g_started_ms;
      Serial.printf(
          "[CameraStream] First acknowledged JPEG frame: %u bytes "
          "int=%uKB largest=%uKB psram=%uKB\n",
          static_cast<unsigned>(jpeg_bytes),
          static_cast<unsigned>(
              heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
          static_cast<unsigned>(
              heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) /
              1024U),
          static_cast<unsigned>(
              heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
    }

    const uint32_t picture_delay = camera_sync::pictureDelayMs(speaker::cameraSyncDelayMs());
    bool presented_ok = true;
    if (picture_delay == 0 && delay_line.empty()) {
      presented_ok = present_frame(full, input, jpeg_bytes);
    } else {
      if (!delay_memory && !delay_unavailable) {
        delay_memory = static_cast<uint8_t*>(heap_caps_malloc(
            camera_sync::kDelayRingBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        delay_unavailable = delay_memory == nullptr;
        delay_line.reset(delay_memory ? camera_sync::kDelayRingBytes : 0);
        if (delay_unavailable) {
          Serial.println("[CameraStream] Lip sync off: no PSRAM for the picture delay");
        }
      }
      size_t offset = 0;
      bool room = delay_memory && delay_line.reserve(jpeg_bytes, &offset);
      while (delay_memory && !room && !delay_line.empty()) {
        delay_line.dropOldest();
        ++sync_skipped;
        room = delay_line.reserve(jpeg_bytes, &offset);
      }
      if (room) {
        memcpy(delay_memory + offset, input, jpeg_bytes);
        delay_line.commit(offset, jpeg_bytes, millis(), picture_delay);
        presented_ok = present_due_frames();
      } else {
        // No ring (or a frame larger than it): this frame goes out unsynced.
        presented_ok = present_frame(full, input, jpeg_bytes);
      }
    }
    if (!presented_ok) {
      stream_ok = false;
      break;
    }
    const uint32_t now = millis();
    if (now - last_fps_ms >= 2000) {
      const uint32_t frames_now = g_worker_frame_count;
      const float fps =
          static_cast<float>(frames_now - frames_logged) * 1000.0f /
          static_cast<float>(now - last_fps_ms);
      const DecodeTimes times = take_decode_times();
      const double timed = times.pictures ? static_cast<double>(times.pictures) : 1.0;
      const double seconds = static_cast<double>(now - last_fps_ms) / 1000.0;
      Serial.printf(
          "[CameraStream] %s: %.1f FPS (buffer_drops=%u) decode=%.1fms "
          "dma_wait=%.1fms jpeg=%.1fKB net=%.1fMbit/s\n",
          full ? "Receive" : "Decode", fps,
          static_cast<unsigned>(g_no_write_buffer_drops.exchange(0)),
          static_cast<double>(times.total_us) / timed / 1000.0,
          static_cast<double>(times.wait_us) / timed / 1000.0,
          static_cast<double>(times.jpeg_bytes) / timed / 1024.0,
          static_cast<double>(times.jpeg_bytes) * 8.0 / seconds / 1000000.0);
      const uint32_t meter_now_us = micros();
      const camera_sync::StreamMeter::PerFrame part = meter.perFrame(meter_now_us - meter_started_us);
      Serial.printf(
          "[CameraStream] Per frame: before=%.1fms inside=%.1fms reading=%.1fms own=%.1fms "
          "(block=%uKB) | idle task away %u ms at most\n",
          static_cast<double>(part.before_ms), static_cast<double>(part.inside_ms),
          static_cast<double>(part.reading_ms), static_cast<double>(part.own_ms),
          static_cast<unsigned>(chunk_bytes / 1024U),
          static_cast<unsigned>(idle_gives_way::takeLongestAwayMs()));
      char share[128];
      core_share.take(share, sizeof(share));
      Serial.printf("[CameraStream] Core %d: %s\n", static_cast<int>(xPortGetCoreID()), share);
      meter.clear();
      meter_started_us = meter_now_us;
      frames_logged = frames_now;
      last_fps_ms = now;
      if (picture_delay > 0 && now - sync_log_ms >= 10000) {
        Serial.printf("[CameraStream] Lip sync: picture waits %u ms for the sound "
                      "(%u frames skipped)\n",
                      static_cast<unsigned>(picture_delay),
                      static_cast<unsigned>(sync_skipped));
        sync_log_ms = now;
        sync_skipped = 0;
      }
    }
    // Block for at least one tick. taskYIELD() alone never schedules lower
    // priority tasks and starved MQTT keepalive during a long 24 FPS camera test.
    vTaskDelay(1);
    idle_gives_way::rest();
  }

#if !CAMERA_STREAM_HW_JPEG
  // Before any closing status: the last picture may still set its own.
  if (!g_picture_beside.finish()) stream_ok = false;
#endif
  heap_caps_free(delay_memory);
  Serial.printf("[CameraStream] TCP ACK stream ended: ok=%s, last data %u ms ago\n",
                stream_ok ? "yes" : "no",
                static_cast<unsigned>(millis() - last_data_ms));
  if (g_stop_requested) {
    set_status(camera_text().camera_stream_stopped);
  } else {
    g_log_wifi_at_end = true;
    bool had_error = false;
    portENTER_CRITICAL(&g_state_mux);
    had_error = g_status_error;
    portEXIT_CRITICAL(&g_state_mux);
    if (!had_error) set_status(camera_text().camera_connection_ended, true);
  }
  finish_camera_task(socket_fd, input);
}

static void camera_task(void*) {
  // Keep all worker-owned objects inside this scope so cleanup completes
  // before FreeRTOS releases the PSRAM-backed task stack.
  run_camera_task();
#if !CAMERA_STREAM_HW_JPEG
  g_soft_decoder.close();
#endif

  bool release_buffers = false;
  portENTER_CRITICAL(&g_state_mux);
  release_buffers = g_release_buffers;
  // Keep the task visible as active until requested buffer cleanup finishes.
  // Otherwise a reopen can allocate/reuse the globals while this old task is
  // still about to free them. If no cleanup was requested, clearing the task
  // under this lock lets a concurrent stop observe the inactive state and do
  // the release itself.
  if (!release_buffers) g_task = nullptr;
  portEXIT_CRITICAL(&g_state_mux);
  if (release_buffers) {
    release_frame_buffers();
    portENTER_CRITICAL(&g_state_mux);
    g_task = nullptr;
    portEXIT_CRITICAL(&g_state_mux);
  }
  // Created WithCaps (stack in PSRAM): a plain vTaskDelete() never frees the
  // 16 KB stack and the task's control block, one more of each per opening.
  vTaskDeleteWithCaps(nullptr);
}

}  // namespace

void camera_stream_keep_jpeg(bool keep) {
  if (keep && !g_keep_jpeg) g_keep_copied = false;
  g_keep_jpeg = keep;
}

bool camera_stream_take_kept_jpeg(uint8_t*& jpeg, size_t& bytes) {
  portENTER_CRITICAL(&g_state_mux);
  jpeg = g_kept_jpeg;
  bytes = g_kept_bytes;
  g_kept_jpeg = nullptr;
  g_kept_bytes = 0;
  portEXIT_CRITICAL(&g_state_mux);
  return jpeg != nullptr;
}

bool camera_stream_start(const char* url, uint32_t corner_rgb, bool full_screen, uint16_t width, uint16_t height) {
  if (!url || !*url) {
    set_status(camera_text().camera_empty_url, true);
    return false;
  }
  if (task_is_active()) {
    set_status(camera_text().camera_already_running, true);
    return false;
  }
  g_full_mode = full_screen;
  g_full_shown = false;
  g_full_on_screen = nullptr;
  // Nothing of an earlier stream is taken for this one's picture.
  g_keep_jpeg = false;
  {
    uint8_t* left = nullptr;
    size_t left_bytes = 0;
    if (camera_stream_take_kept_jpeg(left, left_bytes)) free(left);
  }
  const uint16_t popup_w = width && width <= kWidth ? width : kWidth;
  const uint16_t popup_h = height && height <= camera_geometry::kBoxHeight ? height : kHeight;
  if (!full_screen) {
    g_frame_w = popup_w;
    g_frame_h = popup_h;
  }
  if (full_screen) {
    uint16_t turn_cw = 0;
    if (!Device::displayFullFrameInfo(g_full_width, g_full_height, turn_cw) ||
        !ensure_full_slots()) {
      set_status(camera_text().camera_frame_memory_failed, true);
      return false;
    }
    Serial.printf(
        "[CameraStream] Full-screen JPEG slots ready: %u x %u bytes for "
        "%ux%u frames, psram=%uKB\n",
        static_cast<unsigned>(kFullJpegSlots),
        static_cast<unsigned>(kMaxJpegBytes),
        static_cast<unsigned>(g_full_width),
        static_cast<unsigned>(g_full_height),
        static_cast<unsigned>(
            heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
#if !CAMERA_STREAM_HW_JPEG
    g_full_turn = turn_cw;
    g_full_around[0] = g_full_around[1] = FullAround{};
    g_full_first_logged = false;
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
    g_start_count = 0;
    g_start_last_ms = millis();
#endif
#endif
  } else {
    if (!ensure_frame_buffers()) return false;
    Serial.printf(
        "[CameraStream] JPEG image buffers ready: %u x %u bytes, int=%uKB "
        "largest=%uKB psram=%uKB\n",
        static_cast<unsigned>(kFrameBufferCount),
        static_cast<unsigned>(g_pixel_bytes),
        static_cast<unsigned>(
            heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
        static_cast<unsigned>(
            heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024U),
        static_cast<unsigned>(
            heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
  }

  portENTER_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
    g_frame_states[i] =
        (static_cast<int8_t>(i) == g_displayed_index)
            ? FrameState::Displayed
            : FrameState::Free;
  }
  g_release_buffers = false;
  portEXIT_CRITICAL(&g_state_mux);

  g_url = url;
#if CAMERA_STREAM_DIRECT
  g_corner_fill_swapped = rgb888_to_swapped_rgb565(corner_rgb);
#else
  // The frames are native RGB565 here (the RGB panels' order).
  g_corner_fill_swapped = static_cast<uint16_t>(rgb888_to_swapped_rgb565(corner_rgb) << 8U |
                                                rgb888_to_swapped_rgb565(corner_rgb) >> 8U);
#endif
  g_stop_requested = false;
  g_worker_frame_count = 0;
#if !CAMERA_STREAM_HW_JPEG
  g_jpeg_internal_bytes = 0;
  g_jpeg_psram_bytes = 0;
#endif
  g_no_write_buffer_drops = 0;
  g_presented_frame_count = 0;
  g_presented_fps_ms = millis();
  g_present_gaps.restart();
  g_full_gaps.restart();
  g_present_wait_total_us = 0;
  g_present_copy_total_us = 0;
  g_present_timed_frames = 0;
  g_direct_preview_logged = false;
  g_paths_logged = 0;
  g_direct_fallback_logged = false;
  take_decode_times();
  g_full_frames = 0;
  g_full_failed = 0;
  g_full_decode_total_us = 0;
  g_full_wait_total_us = 0;
  g_full_log_ms = millis();
  g_full_shown = full_screen;
  g_transport_failed = false;
  g_first_shown_ms = 0;
  g_log_wifi_at_end = false;
  g_started_ms = millis();
  g_connected_after_ms = g_first_bytes_after_ms = g_first_read_after_ms = 0;
  const BaseType_t task_core = (ARDUINO_RUNNING_CORE == 0) ? 1 : 0;
  if (xTaskCreatePinnedToCoreWithCaps(
          camera_task, "cameraJpeg", kCameraTaskStackBytes, nullptr, kCameraTaskPriority,
          &g_task, task_core, MALLOC_CAP_SPIRAM) != pdPASS) {
    portENTER_CRITICAL(&g_state_mux);
    g_task = nullptr;
    g_release_buffers = true;
    portEXIT_CRITICAL(&g_state_mux);
    release_frame_buffers();
    set_status(camera_text().camera_task_start_failed, true);
    return false;
  }
  Serial.printf("[CameraStream] Task started: core=%d priority=%u\n",
                static_cast<int>(task_core),
                static_cast<unsigned>(kCameraTaskPriority));
  return true;
}

bool camera_stream_take_shown(CameraPicture& picture) {
  picture = CameraPicture{};
  if (g_full_shown) {
    picture.pixels = g_full_on_screen;
    picture.width = g_full_shown_width;
    picture.height = g_full_shown_height;
    picture.stride = g_full_width;
    return picture.pixels != nullptr;
  }
  portENTER_CRITICAL(&g_state_mux);
  const int8_t index = g_displayed_index;
  if (index >= 0 && index < static_cast<int8_t>(kFrameBufferCount) &&
      g_frame_states[index] == FrameState::Displayed && g_pixels[index]) {
    picture.pixels = picture.owned = g_pixels[index];
    picture.width = g_images[index].header.w;
    picture.height = g_images[index].header.h;
    picture.stride = g_images[index].header.stride / sizeof(uint16_t);
    picture.swapped = CAMERA_STREAM_DIRECT;
    g_pixels[index] = nullptr;
    g_images[index].data = nullptr;
    g_frame_states[index] = FrameState::Free;
    g_displayed_index = -1;
  }
  portEXIT_CRITICAL(&g_state_mux);
  return picture.pixels != nullptr;
}

bool camera_stream_show_first(lv_obj_t* image, CameraPicture& picture) {
  picture = CameraPicture{};
  if (!image || g_full_mode || g_stop_requested) return false;
  int8_t ready = -1;
  portENTER_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
    if (g_frame_states[i] != FrameState::Ready) continue;
    if (ready >= 0) g_frame_states[ready] = FrameState::Free;
    ready = static_cast<int8_t>(i);
  }
  if (ready >= 0) {
    if (g_displayed_index >= 0 && g_frame_states[g_displayed_index] == FrameState::Displayed) {
      g_frame_states[g_displayed_index] = FrameState::Free;
    }
    g_frame_states[ready] = FrameState::Displayed;
    g_displayed_index = ready;
  }
  portEXIT_CRITICAL(&g_state_mux);
  if (ready < 0) return false;
  set_image_source_without_redraw(image, &g_images[ready]);
  lv_obj_clear_flag(image, LV_OBJ_FLAG_HIDDEN);
  if (!g_first_shown_ms) g_first_shown_ms = millis();
  note_presented_frame();
  picture.pixels = g_pixels[ready];
  picture.width = g_images[ready].header.w;
  picture.height = g_images[ready].header.h;
  picture.stride = g_images[ready].header.stride / sizeof(uint16_t);
  picture.swapped = CAMERA_STREAM_DIRECT;
  return true;
}

void camera_stream_stop() {
  const bool was_active = task_is_active();
  g_stop_requested = true;
  // The UI no longer decodes full-screen frames; the worker frees the slots.
  g_full_shown = false;
  g_full_on_screen = nullptr;
  g_first_shown_ms = 0;
#if !CAMERA_STREAM_HW_JPEG
  close_full_decoder();
#endif
  Device::displayEndFullFramePreview();
  Serial.printf("[CameraStream] Stop requested (active=%s)\n",
                was_active ? "yes" : "no");
  bool active = false;
  portENTER_CRITICAL(&g_state_mux);
  g_release_buffers = true;
  active = g_task != nullptr;
  portEXIT_CRITICAL(&g_state_mux);
  if (!active) release_frame_buffers();
}

// Full screen: the newest waiting JPEG decoded straight into the framebuffer the
// panel does not scan, then swapped in. In the UI loop, like the popup's PPA
// presentation it replaces.
static void process_full_frame() {
  int8_t ready = -1;
  portENTER_CRITICAL(&g_state_mux);
  for (uint8_t i = 0; i < kFullJpegSlots; ++i) {
    if (g_full_states[i] == FrameState::Ready) ready = static_cast<int8_t>(i);
  }
  if (ready >= 0) g_full_states[ready] = FrameState::Presenting;
  portEXIT_CRITICAL(&g_state_mux);
  if (ready < 0) return;

  const uint8_t* jpeg = g_full_jpeg[ready];
  const size_t jpeg_bytes = g_full_jpeg_bytes[ready];
  const uint32_t wait_started_us = micros();
  size_t frame_bytes = 0;
  uint16_t* frame = Device::displayAcquireFullFrame(frame_bytes);
  const uint32_t acquired_us = micros();
  bool shown = false;
#if !CAMERA_STREAM_HW_JPEG
  picture_fit::Rect place;
  uint32_t waited_us = acquired_us - wait_started_us;
  if (!frame) {
    ++g_full_failed;
  } else if (decode_full_frame(jpeg, jpeg_bytes, frame, place, waited_us)) {
    const uint32_t decode_us = micros() - wait_started_us - waited_us;
    shown = Device::displaySubmitFullFrame();
    if (shown) {
      g_full_on_screen = frame + static_cast<size_t>(place.y) * g_full_width + place.x;
      g_full_shown_width = static_cast<uint16_t>(place.w);
      g_full_shown_height = static_cast<uint16_t>(place.h);
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
      note_start_picture(millis());
#endif
      if (!g_first_shown_ms) g_first_shown_ms = millis();
      g_full_gaps.note(millis());
      ++g_full_frames;
      g_full_decode_total_us += decode_us;
      g_full_wait_total_us += waited_us;
    } else {
      ++g_full_failed;
    }
  } else {
    ++g_full_failed;
  }
#else
  jpeg_decode_picture_info_t info{};
  if (!frame || !ensure_jpeg_decoder()) {
    ++g_full_failed;
  } else if (jpeg_decoder_get_info(jpeg, static_cast<uint32_t>(jpeg_bytes), &info) != ESP_OK ||
             info.width != g_full_width || info.height != g_full_height) {
    if (g_full_failed++ == 0) {
      Serial.printf("[CameraStream] Full-screen frame %ux%u, expected %ux%u\n",
                    static_cast<unsigned>(info.width), static_cast<unsigned>(info.height),
                    static_cast<unsigned>(g_full_width), static_cast<unsigned>(g_full_height));
    }
  } else {
    jpeg_decode_cfg_t decode_config{};
    decode_config.output_format = JPEG_DECODE_OUT_FORMAT_RGB565;
    // BGR order is the decoder's little-endian RGB565, the framebuffer's
    // own order (jpeg_types.h).
    decode_config.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;
    decode_config.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
    uint32_t decoded_bytes = 0;
    esp_err_t result = ESP_FAIL;
    uint32_t decode_us = 0;
    {
      Dma2dArbiterGuard dma2d_guard(100);
      if (dma2d_guard.locked()) {
        const uint32_t decode_started_us = micros();
        result = jpeg_decoder_process(
            g_jpeg_decoder, &decode_config, jpeg, static_cast<uint32_t>(jpeg_bytes),
            reinterpret_cast<uint8_t*>(frame), static_cast<uint32_t>(frame_bytes),
            &decoded_bytes);
        decode_us = micros() - decode_started_us;
        if (result != ESP_OK || decoded_bytes < frame_bytes) {
          // A potentially wedged decoder goes while the arbiter is held.
          jpeg_del_decoder_engine(g_jpeg_decoder);
          g_jpeg_decoder = nullptr;
        }
      }
    }
    if (result == ESP_OK && decoded_bytes >= frame_bytes) {
      shown = Device::displaySubmitFullFrame();
      if (shown) {
        g_full_on_screen = frame;
        g_full_shown_width = g_full_width;
        g_full_shown_height = g_full_height;
        if (!g_first_shown_ms) g_first_shown_ms = millis();
        g_full_gaps.note(millis());
        ++g_full_frames;
        g_full_decode_total_us += decode_us;
        g_full_wait_total_us += acquired_us - wait_started_us;
      }
    }
    if (!shown && g_full_failed++ == 0) {
      Serial.printf("[CameraStream] Full-screen frame not shown: %s bytes=%u/%u\n",
                    esp_err_to_name(result), static_cast<unsigned>(decoded_bytes),
                    static_cast<unsigned>(frame_bytes));
    }
  }
#endif

  portENTER_CRITICAL(&g_state_mux);
  g_full_states[ready] = FrameState::Free;
  portEXIT_CRITICAL(&g_state_mux);

  const uint32_t now = millis();
  if (now - g_full_log_ms < 2000) return;
  const double frames = g_full_frames ? static_cast<double>(g_full_frames) : 1.0;
  Serial.printf(
      "[CameraStream] Full screen: %.1f FPS decode=%.1fms swap_wait=%.1fms failed=%u "
      "gap=%u-%ums\n",
      static_cast<double>(g_full_frames) * 1000.0 / static_cast<double>(now - g_full_log_ms),
      static_cast<double>(g_full_decode_total_us) / frames / 1000.0,
      static_cast<double>(g_full_wait_total_us) / frames / 1000.0,
      static_cast<unsigned>(g_full_failed),
      static_cast<unsigned>(g_full_gaps.min_ms),
      static_cast<unsigned>(g_full_gaps.max_ms));
  g_full_gaps.startLine();
  g_full_frames = 0;
  g_full_failed = 0;
  g_full_decode_total_us = 0;
  g_full_wait_total_us = 0;
  g_full_log_ms = now;
}

// Once after a stream ended on its own: the Wi-Fi signal at that moment, to
// tell a weak or interrupted radio from other causes (#116).
static void log_wifi_at_stream_end() {
  if (!g_log_wifi_at_end) return;
  g_log_wifi_at_end = false;
  if (networkTransport.activeKind() != NetworkTransportKind::Wifi) return;
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[CameraStream] Wi-Fi at stream end: not connected");
    return;
  }
  Serial.printf("[CameraStream] Wi-Fi at stream end: RSSI %d dBm\n",
                static_cast<int>(WiFi.RSSI()));
}

#if !CAMERA_STREAM_HW_JPEG
// The popup's picture straight into the framebuffer (rgb_full_frames.h). Under a
// card that covers it, over a page that moves and in a frame drawn out of sight
// it stays LVGL's.
static bool show_past_lvgl(lv_obj_t* image, const lv_image_dsc_t& picture) {
  lv_area_t area{};
  lv_obj_get_coords(image, &area);
  lv_display_t* const display = lv_obj_get_display(image);
  // Before the popup itself is drawn LVGL would paint over it at once.
  const bool drawn = !lv_obj_has_flag(image, LV_OBJ_FLAG_HIDDEN) && display && lv_display_is_invalidation_enabled(display);
  if (!drawn || lv_area_get_width(&area) != static_cast<int32_t>(picture.header.w) ||
      lv_area_get_height(&area) != static_cast<int32_t>(picture.header.h) || upper_layers::cover(image)) {
    return false;
  }
  rgb_full_frames::Window window;
  window.x = area.x1;
  window.y = area.y1;
  window.w = picture.header.w;
  window.h = picture.header.h;
  window.stride = static_cast<int32_t>(picture.header.stride / sizeof(uint16_t));
  window.pixels = reinterpret_cast<const uint16_t*>(picture.data);
  if (!rgb_full_frames::show(window)) return false;
  g_present_wait_total_us += window.waited_us;
  g_present_copy_total_us += window.copied_us;
  return true;
}
#endif

void camera_stream_process_ui(lv_obj_t* image, lv_obj_t* status_label) {
  log_wifi_at_stream_end();
  if (g_full_shown) {
    process_full_frame();
    return;
  }
  if (!image) return;
  int8_t ready = -1;
  bool direct_preview = false;
  bool can_try_direct_preview = false;
  bool drop_unpresented_frame = false;
  // If the display PPA has entered its short self-healing cooldown, keep the
  // last frame. Repainting the full video area during recovery would make
  // every other LVGL interaction sluggish and fight the recovery.
  bool take_frame = !Device::ppaCooldownActive();
#if !CAMERA_STREAM_DIRECT
  // Nothing from a stream being stopped: between popup and full screen the
  // other view's last frame showed (b327), from a buffer the ending task
  // frees while LVGL still points at it.
  take_frame = take_frame && !g_stop_requested;
#endif
  if (take_frame) {
    portENTER_CRITICAL(&g_state_mux);
    for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
      if (g_frame_states[i] == FrameState::Ready) {
        ready = static_cast<int8_t>(i);
      }
    }
    if (ready >= 0) {
      for (uint8_t i = 0; i < kFrameBufferCount; ++i) {
        if (static_cast<int8_t>(i) != ready &&
            g_frame_states[i] == FrameState::Ready) {
          g_frame_states[i] = FrameState::Free;
        }
      }
      // Claim the source before dropping the lock. Otherwise the decoder may
      // select this Ready buffer for its next frame while PPA is still reading
      // it, which previously produced intermittent square corruption.
      g_frame_states[ready] = FrameState::Presenting;
      can_try_direct_preview = true;
    }
    portEXIT_CRITICAL(&g_state_mux);
  }

#if !CAMERA_STREAM_DIRECT
  // On the S31 LVGL draws the frame in this loop pass, on the S3 only where it
  // cannot go straight into the framebuffer (show_past_lvgl()). A
  // buffer is reused with new pixels and, popup or full screen, a new size:
  // no cache may keep its old picture or header.
  bool past_lvgl = false;
  if (ready >= 0 && can_try_direct_preview) {
    const uint32_t started_us = micros();
    lv_image_cache_drop(&g_images[ready]);
    lv_image_header_cache_drop(&g_images[ready]);
#if !CAMERA_STREAM_HW_JPEG
    past_lvgl = show_past_lvgl(image, g_images[ready]);
#endif
    if (past_lvgl) {
      set_image_source_without_redraw(image, &g_images[ready]);
    } else {
      lv_image_set_src(image, &g_images[ready]);
      lv_obj_invalidate(image);
      g_present_copy_total_us += micros() - started_us;
    }
    direct_preview = true;
    if (!g_first_shown_ms) g_first_shown_ms = millis();
    ++g_present_timed_frames;
    // The first picture is LVGL's, it draws the popup with it; a line for each way.
    if (!(g_paths_logged & (past_lvgl ? 2U : 1U))) {
      g_paths_logged |= past_lvgl ? 2U : 1U;
      Serial.printf("[CameraStream] Presentation path: %s, %s decode %ux%u\n",
                    past_lvgl ? "framebuffer, behind the read-out" : "LVGL image",
                    CAMERA_STREAM_HW_JPEG ? "hardware" : "software",
                    static_cast<unsigned>(g_images[ready].header.w),
                    static_cast<unsigned>(g_images[ready].header.h));
    }
  }
#else
  if (ready >= 0 && can_try_direct_preview) {
    lv_area_t area{};
    lv_obj_get_coords(image, &area);
    const uint32_t wait_started_us = micros();
    Device::displayWaitFrameStart();
    const uint32_t copy_started_us = micros();
    direct_preview = Device::displayTryFullFramePreview(
        area.x1, area.y1, g_frame_w, g_frame_h, frame_stride(),
        g_pixels[ready], g_pixel_bytes,
        true);  // JPEG output is RGB565 byte-swapped for LVGL.
    if (direct_preview) {
      if (!g_first_shown_ms) g_first_shown_ms = millis();
      const uint32_t copy_finished_us = micros();
      g_present_wait_total_us += copy_started_us - wait_started_us;
      g_present_copy_total_us += copy_finished_us - copy_started_us;
      ++g_present_timed_frames;
    }
    if (direct_preview && !g_direct_preview_logged) {
      g_direct_preview_logged = true;
      Serial.println(
          "[CameraStream] Presentation path: direct device output "
          "(source buffer and LVGL synchronized)");
    } else if (!direct_preview && !g_direct_fallback_logged) {
      g_direct_fallback_logged = true;
      Serial.println(
          "[CameraStream] Direct device output unavailable; "
          "frame skipped to keep LVGL responsive");
    }
    drop_unpresented_frame = !direct_preview;
  }

  // Direct PPA bypasses LVGL, but LVGL can still repaint the popup after a
  // Bridge/UI update. Point it at this exact presented frame without scheduling
  // another expensive image redraw. The buffer then stays Displayed/protected
  // until the next successful presentation, so an incidental LVGL repaint can
  // never copy pieces of the old first frame over the live camera picture.
  if (ready >= 0 && direct_preview) {
    set_image_source_without_redraw(image, &g_images[ready]);
  }
#endif

#if CAMERA_STREAM_DIRECT
  constexpr bool past_lvgl = true;
#endif
  if (direct_preview) {
    // The frame already lies on the panel: LVGL drawing the whole picture again only
    // stalls the loop (it draws from this frame whenever something over it changes).
    lv_display_t* display = lv_obj_get_display(image);
    const bool invalidating = past_lvgl && display && lv_display_is_invalidation_enabled(display);
    if (invalidating) lv_display_enable_invalidation(display, false);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_HIDDEN);
    if (invalidating) lv_display_enable_invalidation(display, true);
  }

  if (ready >= 0) {
    portENTER_CRITICAL(&g_state_mux);
    if (drop_unpresented_frame) {
      g_frame_states[ready] = FrameState::Free;
    } else {
      if (g_displayed_index >= 0 &&
          g_displayed_index < static_cast<int8_t>(kFrameBufferCount) &&
          g_frame_states[g_displayed_index] == FrameState::Displayed) {
        g_frame_states[g_displayed_index] = FrameState::Free;
      }
      g_frame_states[ready] = FrameState::Displayed;
      g_displayed_index = ready;
    }
    portEXIT_CRITICAL(&g_state_mux);
  }

  if (ready >= 0 && !drop_unpresented_frame) note_presented_frame();

  char status[sizeof(g_status)] = "";
  bool status_error = false;
  bool status_changed = false;
  portENTER_CRITICAL(&g_state_mux);
  if (g_status_sequence != g_ui_status_sequence) {
    snprintf(status, sizeof(status), "%s", g_status);
    status_error = g_status_error;
    g_ui_status_sequence = g_status_sequence;
    status_changed = true;
  }
  portEXIT_CRITICAL(&g_state_mux);
  if (status_changed && status_label) {
    lv_label_set_text(status_label, status);
    lv_obj_set_style_text_color(
        status_label,
        status_error ? lv_color_hex(0xFF6B6B) : lv_color_hex(ui_theme::text_secondary()), 0);
  }
}

void camera_stream_set_external_status(const char* text, bool error) {
  set_status(text, error);
}

bool camera_stream_status_is_error() {
  portENTER_CRITICAL(&g_state_mux);
  const bool error = g_status_error;
  portEXIT_CRITICAL(&g_state_mux);
  return error;
}

bool camera_stream_is_active() {
  return task_is_active();
}

uint32_t camera_stream_first_frame_ms() { return g_first_shown_ms; }

void camera_stream_log_opening() {
  if (!g_first_shown_ms) return;
  Serial.printf("[CameraStream] Opening: connected after %u ms, first bytes %u, first picture in %u, shown %u\n",
                static_cast<unsigned>(g_connected_after_ms.load()), static_cast<unsigned>(g_first_bytes_after_ms.load()),
                static_cast<unsigned>(g_first_read_after_ms.load()), static_cast<unsigned>(g_first_shown_ms - g_started_ms));
}

bool camera_stream_take_transport_failure() {
  if (!g_transport_failed || task_is_active()) return false;
  g_transport_failed = false;
  return true;
}

bool camera_stream_debug_pause(uint32_t ms) {
  if (!task_is_active() || ms == 0) return false;
  g_debug_pause_ms = ms;
  return true;
}

#else

void camera_stream_keep_jpeg(bool) {}
bool camera_stream_take_kept_jpeg(uint8_t*&, size_t&) { return false; }

bool camera_stream_start(const char*, uint32_t, bool, uint16_t, uint16_t) {
  camera_stream_set_external_status(
      i18n::strings(configManager.getConfig().language).camera_device_only,
      true);
  return false;
}

bool camera_stream_take_shown(CameraPicture&) { return false; }
bool camera_stream_show_first(lv_obj_t*, CameraPicture&) { return false; }
void camera_stream_stop() {}
void camera_stream_process_ui(lv_obj_t*, lv_obj_t*) {}
void camera_stream_set_external_status(const char*, bool) {}
bool camera_stream_status_is_error() { return false; }
bool camera_stream_is_active() { return false; }
uint32_t camera_stream_first_frame_ms() { return 0; }
void camera_stream_log_opening() {}
bool camera_stream_take_transport_failure() { return false; }
bool camera_stream_debug_pause(uint32_t) { return false; }

#endif

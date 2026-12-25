#include "src/devices/common/p4_dsi_camera_presenter.h"
#include "src/devices/common/full_frame_paint.h"
#include "src/devices/common/p4_dsi_cpu_rotate.h"
#include "src/devices/common/p4_dsi_page_slide.h"
#include "src/devices/common/p4_dsi_writeback.h"
#include "src/devices/common/p4_frame_copier.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <cstring>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <freertos/task.h>

#include "src/core/hardware/board_hal.h"
#include "src/core/diagnostics/crash_log.h"
#include "src/core/display/dma2d_arbiter.h"

namespace p4_dsi_camera_presenter {
namespace {

constexpr uintptr_t kCacheLineSize = 64;
constexpr uint32_t kDma2dLockTimeoutMs = 25;
constexpr uint32_t kRefreshTimeoutMs = 50;
constexpr uint32_t kFaultCooldownMs = 1200;
// The gentle copy of 2 MB takes about 80 ms.
constexpr uint32_t kCopyTimeoutMs = 400;

Presenter* g_presenter = nullptr;

bool rectInside(int32_t x, int32_t y, int32_t w, int32_t h,
                int32_t bounds_w, int32_t bounds_h) {
  return x >= 0 && y >= 0 && w > 0 && h > 0 && x <= bounds_w - w &&
         y <= bounds_h - h;
}

}  // namespace

[[noreturn]] void restartAfterPpaTimeout(
    const char* device_name, const char* operation, int32_t x, int32_t y,
    int32_t w, int32_t h, int32_t source_stride, uint8_t rotation,
    uint32_t waited_ms) {
  restartAfterDisplayTimeout(device_name, operation, x, y, w, h,
                             source_stride, rotation, waited_ms);
}

[[noreturn]] void restartAfterDisplayTimeout(
    const char* device_name, const char* operation, int32_t x, int32_t y,
    int32_t w, int32_t h, int32_t source_stride, uint8_t rotation,
    uint32_t waited_ms) {
  const char* safe_device = device_name ? device_name : "P4 DSI";
  const char* safe_operation = operation ? operation : "PPA operation";
  String detail;
  detail.reserve(192);
  detail += "Device: ";
  detail += safe_device;
  detail += "\nOperation: ";
  detail += safe_operation;
  detail += "\nGeometry: ";
  detail += String(x);
  detail += ",";
  detail += String(y);
  detail += " ";
  detail += String(w);
  detail += "x";
  detail += String(h);
  detail += " stride=";
  detail += String(source_stride);
  detail += " rotation=";
  detail += String(rotation & 0x03U);
  detail += " waited_ms=";
  detail += String(waited_ms);
  detail += "\nDisplay pipeline resources were quarantined before restart.";
  CrashLog::appendDisplayPipelineTimeoutReport(detail);
  Serial.printf(
      "[P4PPA/%s] %s completion missing after %lu ms; restarting with "
      "buffers quarantined\n",
      safe_device, safe_operation, static_cast<unsigned long>(waited_ms));
  BoardHAL::restart();
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// A turned layout's transform: the other one than the driver's own (a panel
// upright by itself shows its upright UI straight, a landscape panel and the
// JC4880 in landscape a quarter turned).
static Transform turned(Transform own) {
  return own == Transform::Portrait90Or270 ? Transform::Native0Or180 : Transform::Portrait90Or270;
}

bool Presenter::init(const Config& config, esp_lcd_panel_handle_t panel,
                     SemaphoreHandle_t refresh_done,
                     uint16_t* framebuffer0, uint16_t* framebuffer1) {
  config_ = config;
  own_transform_ = config.transform;
  if (upright_) config_.transform = turned(own_transform_);
  panel_ = panel;
  refresh_done_ = refresh_done;
  framebuffers_[0] = framebuffer0;
  framebuffers_[1] = framebuffer1;
  active_index_ = 0;
  hidden_ui_ = false;
  double_buffer_active_ = false;
  refresh_pending_ = false;
  fault_cooldown_until_ms_ = 0;
  resetMirrorDirty();
  ready_ = panel_ && refresh_done_ && framebuffers_[0] && framebuffers_[1] &&
           config_.panel_width > 0 && config_.panel_height > 0;
  if (ready_) g_presenter = this;
  // The rows the panel reads, for the waits before narrow writes.
  if (ready_) p4_dsi_readout::setPanelRows(static_cast<uint32_t>(config_.panel_height));
  return ready_;
}

void Presenter::setUpright(bool upright) {
  upright_ = upright;
  config_.transform = upright ? turned(own_transform_) : own_transform_;
  Serial.printf("[CameraDisplay/%s] UI %s\n", config_.device_name ? config_.device_name : "P4",
                upright ? "turned against the driver's own" : "the driver's own");
}

bool Presenter::drawUpright(int32_t x, int32_t y, int32_t w, int32_t h,
                            const uint16_t* data, uint8_t rotation) {
  uint16_t* framebuffer = activeFramebuffer();
  if (!framebuffer || !data ||
      !rectInside(x, y, w, h, config_.panel_width, config_.panel_height)) {
    return false;
  }
  const bool flipped = (rotation & 0x02U) != 0;
  const int32_t dst_x = flipped ? config_.panel_width - x - w : x;
  const int32_t dst_y = flipped ? config_.panel_height - y - h : y;
  // The wait comes before the copy: copied pixels lie in the cache, and lines
  // the cache gives up on its own reach the framebuffer early. A hidden frame
  // is not read by the panel and waits for nothing.
  if (before_write_ && !hidden_ui_) before_write_(dst_y, h);
  const uint32_t copy_start_us = micros();
  p4_dsi_cpu_rotate::copy_into(framebuffer, config_.panel_width, config_.panel_width,
                               config_.panel_height, x, y, w, h, data, flipped);
  const bool flushed = flushFramebufferRect(framebuffer, dst_x, dst_y, w, h);
  if (after_write_) after_write_(h, micros() - copy_start_us);
  return flushed && noteUiWrite(dst_x, dst_y, w, h, false);
}

size_t Presenter::framebufferBytes() const {
  return static_cast<size_t>(config_.panel_width) *
         static_cast<size_t>(config_.panel_height) * sizeof(uint16_t);
}

uint16_t* Presenter::activeFramebuffer() const {
  return ready_ ? framebuffers_[active_index_] : nullptr;
}

uint16_t* Presenter::inactiveFramebuffer() const {
  return ready_ ? framebuffers_[active_index_ ^ 1U] : nullptr;
}

bool Presenter::syncCache(const void* data, size_t bytes,
                          bool memory_to_cache) const {
  if (!data || bytes == 0) return false;
  const uintptr_t start = reinterpret_cast<uintptr_t>(data);
  const uintptr_t aligned_start = start & ~(kCacheLineSize - 1U);
  const uintptr_t end = start + bytes;
  const uintptr_t aligned_end =
      (end + kCacheLineSize - 1U) & ~(kCacheLineSize - 1U);
  if (aligned_end <= aligned_start) return false;
  uint32_t flags = ESP_CACHE_MSYNC_FLAG_TYPE_DATA;
  if (memory_to_cache) {
    flags |= ESP_CACHE_MSYNC_FLAG_DIR_M2C |
             ESP_CACHE_MSYNC_FLAG_INVALIDATE;
  } else {
    flags |= ESP_CACHE_MSYNC_FLAG_DIR_C2M;
  }
  return esp_cache_msync(reinterpret_cast<void*>(aligned_start),
                         aligned_end - aligned_start, flags) == ESP_OK;
}

bool Presenter::syncFramebufferSpan(uint16_t* framebuffer, int32_t x,
                                    int32_t y, int32_t w, int32_t h,
                                    bool memory_to_cache) const {
  if (!framebuffer ||
      !rectInside(x, y, w, h, config_.panel_width, config_.panel_height)) {
    return false;
  }
  uint16_t* first =
      framebuffer + static_cast<size_t>(y) * config_.panel_width + x;
  const size_t span_pixels =
      static_cast<size_t>(h - 1) * config_.panel_width + w;
  return syncCache(first, span_pixels * sizeof(uint16_t), memory_to_cache);
}

bool Presenter::flushFramebufferRect(const uint16_t* framebuffer, int32_t x,
                                     int32_t y, int32_t w, int32_t h) const {
  if (!framebuffer ||
      !rectInside(x, y, w, h, config_.panel_width, config_.panel_height)) {
    return false;
  }
  bool synced = true;
  p4_dsi_writeback::rect(framebuffer, config_.panel_width, x, y, w, h,
                         [&](const uint16_t* first, size_t bytes) {
                           synced = syncCache(first, bytes, false) && synced;
                         });
  return synced;
}

void Presenter::resetMirrorDirty() {
  mirror_dirty_ = false;
  dirty_x1_ = 0;
  dirty_y1_ = 0;
  dirty_x2_ = 0;
  dirty_y2_ = 0;
}

void Presenter::markMirrorDirty(int32_t x, int32_t y, int32_t w, int32_t h) {
  if (!double_buffer_active_ || w <= 0 || h <= 0) return;
  if (!mirror_dirty_) {
    dirty_x1_ = x;
    dirty_y1_ = y;
    dirty_x2_ = x + w - 1;
    dirty_y2_ = y + h - 1;
    mirror_dirty_ = true;
    return;
  }
  if (x < dirty_x1_) dirty_x1_ = x;
  if (y < dirty_y1_) dirty_y1_ = y;
  const int32_t x2 = x + w - 1;
  const int32_t y2 = y + h - 1;
  if (x2 > dirty_x2_) dirty_x2_ = x2;
  if (y2 > dirty_y2_) dirty_y2_ = y2;
}

bool Presenter::noteUiWrite(int32_t x, int32_t y, int32_t w, int32_t h,
                            bool ppa_writer) {
  uint16_t* active = activeFramebuffer();
  if (!active ||
      !rectInside(x, y, w, h, config_.panel_width, config_.panel_height)) {
    return false;
  }
  if (ppa_writer && !syncFramebufferSpan(active, x, y, w, h, true)) {
    return false;
  }
  markMirrorDirty(x, y, w, h);
  return true;
}

bool Presenter::beginHiddenUi() {
  if (!ready_ || double_buffer_active_ || full_frames_) return false;
  // A page that only gives way shows a strip of the other framebuffer.
  if (sliding_ && display_slide::only_pulled()) endSlide(true);
  if (hidden_ui_) return true;
  // The framebuffer out of sight may still be read until the refresh after
  // the last swap.
  finishPendingSwap();
  uint16_t* hidden = inactiveFramebuffer();
  // As in begin(): no dirty CPU line of it may be evicted over a PPA result.
  if (!hidden || !syncCache(hidden, framebufferBytes(), false)) return false;
  active_index_ ^= 1U;
  hidden_ui_ = true;
  return true;
}

bool Presenter::showHiddenUi() {
  if (!hidden_ui_) return false;
  if (sliding_) return false;
  hidden_ui_ = false;
  const esp_err_t swap_err = esp_lcd_panel_draw_bitmap(
      panel_, 0, 0, config_.panel_width, config_.panel_height,
      framebuffers_[active_index_]);
  if (swap_err != ESP_OK) {
    // The panel keeps reading the other one: the UI goes on there.
    active_index_ ^= 1U;
    Serial.printf("[CameraDisplay/%s] Hidden UI frame not shown: %d\n",
                  config_.device_name ? config_.device_name : "P4",
                  static_cast<int>(swap_err));
    return false;
  }
  // As in swapTo(): the next refresh after this point reads the new one.
  drainRefreshSignal();
  refresh_pending_ = true;
  return true;
}

p4_dsi_slide_engine::Surface Presenter::slideSurface() const {
  return {panel_, {framebuffers_[0], framebuffers_[1]}, config_.panel_width, config_.panel_height, refresh_done_, config_.device_name};
}

bool Presenter::initSlides() { return ready_ && p4_dsi_slide_engine::init(slideSurface()); }

bool Presenter::slideReady(PageWay way, p4_dsi_slide_engine::Turn turn) const {
  return ready_ && !double_buffer_active_ && !full_frames_ && !hidden_ui_ && !sliding_ && p4_dsi_slide_engine::ready(way, turn);
}

bool Presenter::beginSlide(PageWay way, p4_dsi_slide_engine::Turn turn, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
  if (!slideReady(way, turn) || !beginHiddenUi()) return false;
  if (!p4_dsi_slide_engine::begin(slideSurface(), turn, way, head, strip, background, edge, activeFramebuffer(), inactiveFramebuffer())) {
    active_index_ ^= 1U;
    hidden_ui_ = false;
    return false;
  }
  sliding_ = true;
  // Without a page that comes the UI goes on in the one on show.
  if (display_slide::only_pulled()) {
    active_index_ ^= 1U;
    hidden_ui_ = false;
  }
  return true;
}

bool Presenter::cardReady() const {
  return ready_ && !double_buffer_active_ && !full_frames_ && !hidden_ui_ && !sliding_ && !upright_ &&
         own_transform_ == Transform::Portrait90Or270 && p4_dsi_page_slide::cards_ready() && !p4_dsi_page_slide::active();
}

bool Presenter::beginCard(const card_grow::Card& wanted, uint8_t rotation, card_grow::Rect& redraw) {
  const card_grow::Rect& card = wanted.rect;
  const card_grow::Rect& outer = wanted.outer;
  const int32_t ui_w = config_.panel_height;
  const int32_t ui_h = config_.panel_width;
  if (card.x < 0 || card.y < 0 || card.w <= 0 || card.h <= 0 || card.x + card.w > ui_w || card.y + card.h > ui_h ||
      !cardReady() || !beginHiddenUi()) {
    return false;
  }
  uint16_t* const hidden = activeFramebuffer();
  const uint16_t* const shown = inactiveFramebuffer();
  const bool flipped = (rotation & 0x02U) != 0;
  // The panel's rows are the screen's columns: those of the card are drawn
  // from top to bottom, the ones beside it lie in memory in one stretch each.
  const int32_t left = card_grow::clamp(outer.x, 0, card.x);
  const int32_t right = card_grow::clamp(outer.x + outer.w, card.x + card.w, ui_w);
  const int32_t first = flipped ? ui_w - right : left;
  const int32_t end = flipped ? ui_w - left : right;
  p4_frame_copier::Job jobs[2];
  uint32_t count = 0;
  const auto copy_rows = [&](int32_t from_row, int32_t to_row) {
    if (to_row <= from_row) return;
    const size_t at = static_cast<size_t>(from_row) * ui_h;
    jobs[count].to = reinterpret_cast<uint8_t*>(hidden + at);
    jobs[count].from = reinterpret_cast<const uint8_t*>(shown + at);
    jobs[count].bytes = static_cast<uint32_t>(to_row - from_row) * static_cast<uint32_t>(ui_h) * sizeof(uint16_t);
    ++count;
  };
  copy_rows(0, first);
  copy_rows(end, ui_w);
  p4_frame_copier::cancel();
  const bool copying = count > 0 && p4_frame_copier::start(jobs, count);
  redraw = copying ? card_grow::Rect{left, 0, right - left, ui_h} : card_grow::Rect{0, 0, ui_w, ui_h};

  card_ = Card();
  card_.active = true;
  card_.flipped = flipped;
  card_.card = wanted;
  // Its upper and lower edge on the DMA's whole words.
  card_.card.rect.y = card.y / 4 * 4;
  card_.card.rect.h = (card.y + card.h + 3) / 4 * 4 - card_.card.rect.y;
  sliding_ = true;
  return true;
}

void Presenter::waitCard() {
  if (sliding_ && card_.active && !p4_dsi_page_slide::active()) p4_frame_copier::wait(60);
}

bool Presenter::runCard() {
  if (!sliding_ || !card_.active) return false;
  waitCard();
  card_.drawn = true;
  p4_dsi_page_slide::Start start;
  start.is_card = true;
  start.flipped = card_.flipped;
  start.card = card_.card;
  // `from` is the screen without the card.
  const bool opening = card_.card.opening;
  start.from = opening ? inactiveFramebuffer() : activeFramebuffer();
  start.to = opening ? activeFramebuffer() : inactiveFramebuffer();
  return p4_dsi_page_slide::begin_card(start);
}

void Presenter::endSlide(bool forward) {
  if (!sliding_) return;
  waitCard();
  const bool never_drawn = card_.active && !card_.drawn;
  card_.active = false;
  sliding_ = false;
  if (never_drawn) {
    // What LVGL still has to draw goes into the framebuffer on show.
    active_index_ ^= 1U;
    hidden_ui_ = false;
    return;
  }
  if (display_slide::only_pulled()) {
    p4_dsi_page_slide::end();
    return;
  }
  // The driver learns the new framebuffer before it reads on by itself, or it
  // would show the old one for a picture.
  if (forward) showHiddenUi();
  p4_dsi_page_slide::end();
}

bool Presenter::startCopy(uint16_t* to, const uint16_t* from) {
  copy_to_ = nullptr;
  copy_from_ = nullptr;
  if (!to || !from || !p4_frame_copier::init()) return false;
  // The DMA reads and writes memory: what the CPU holds of the source goes
  // there first, and no line it holds of the target may follow later.
  if (!syncCache(from, framebufferBytes(), false) || !syncCache(to, framebufferBytes(), false) ||
      !syncCache(to, framebufferBytes(), true)) {
    return false;
  }
  p4_frame_copier::Job job;
  job.to = reinterpret_cast<uint8_t*>(to);
  job.from = reinterpret_cast<const uint8_t*>(from);
  job.bytes = static_cast<uint32_t>(framebufferBytes());
  // Gentle: nobody waits for it, and not every panel was tested beside the
  // faster one (p4_dsi_page_slide.cpp).
  if (!p4_frame_copier::start(&job, 1, p4_frame_copier::kGentle)) return false;
  copy_to_ = to;
  copy_from_ = from;
  return true;
}

bool Presenter::settleCopy() {
  if (!copy_to_) return true;
  uint16_t* const to = copy_to_;
  const uint16_t* const from = copy_from_;
  copy_to_ = nullptr;
  copy_from_ = nullptr;
  if (p4_frame_copier::wait(kCopyTimeoutMs)) return syncCache(to, framebufferBytes(), true);
  p4_frame_copier::cancel();
  Serial.printf("[CameraDisplay/%s] The copy beside the UI did not end; done by the CPU\n",
                config_.device_name ? config_.device_name : "P4");
  if (!syncCache(from, framebufferBytes(), true)) return false;
  std::memcpy(to, from, framebufferBytes());
  return syncCache(to, framebufferBytes(), false);
}

void Presenter::dropCopy() {
  if (!copy_to_) return;
  p4_frame_copier::cancel();
  syncCache(copy_to_, framebufferBytes(), true);
  copy_to_ = nullptr;
  copy_from_ = nullptr;
}

void Presenter::prepare() {
  // A hidden frame, a page or a card under way needs that framebuffer; the
  // first picture then copies as before (begin()).
  if (!ready_ || double_buffer_active_ || full_frames_ || hidden_ui_ || sliding_) return;
  finishPendingSwap();
  if (!startCopy(inactiveFramebuffer(), activeFramebuffer())) return;
  // From here on every UI write is marked and copied again with the picture.
  resetMirrorDirty();
  double_buffer_active_ = true;
}

void prepareStream() {
  if (g_presenter) g_presenter->prepare();
}

bool Presenter::begin(bool covers_panel) {
  if (double_buffer_active_) return settleCopy();
  endSlide(true);
  // A hidden UI frame under way is shown first: the stream starts from it.
  showHiddenUi();
  finishPendingSwap();
  uint16_t* active = activeFramebuffer();
  uint16_t* inactive = inactiveFramebuffer();
  if (!active || !inactive) return false;
  // A partial frame (a camera stream) lands on a copy of the UI. A frame
  // that fills the panel (the screensaver, each opening and slide) replaces
  // every pixel, and the 2 MB copy before it cost the V2 tens of ms (b307).
  if (!covers_panel) {
    if (!syncFramebufferSpan(active, 0, 0, config_.panel_width,
                             config_.panel_height, true)) {
      return false;
    }
    std::memcpy(inactive, active, framebufferBytes());
  }
  // Written back either way: no dirty CPU line of the inactive framebuffer
  // may be evicted over the PPA result later.
  if (!syncCache(inactive, framebufferBytes(), false)) return false;
  resetMirrorDirty();
  double_buffer_active_ = true;
  Serial.printf("[CameraDisplay/%s] DSI double buffering enabled: fb%u -> fb%u\n",
                config_.device_name ? config_.device_name : "P4",
                static_cast<unsigned>(active_index_),
                static_cast<unsigned>(active_index_ ^ 1U));
  return true;
}

bool Presenter::syncUiToInactive() {
  if (!double_buffer_active_ || !mirror_dirty_) return true;
  uint16_t* active = activeFramebuffer();
  uint16_t* inactive = inactiveFramebuffer();
  if (!active || !inactive) return false;

  const int32_t x = dirty_x1_;
  const int32_t y = dirty_y1_;
  const int32_t w = dirty_x2_ - dirty_x1_ + 1;
  const int32_t h = dirty_y2_ - dirty_y1_ + 1;
  const size_t row_bytes = static_cast<size_t>(w) * sizeof(uint16_t);
  for (int32_t row = 0; row < h; ++row) {
    const size_t offset =
        static_cast<size_t>(y + row) * config_.panel_width + x;
    std::memcpy(inactive + offset, active + offset, row_bytes);
  }
  if (!flushFramebufferRect(inactive, x, y, w, h)) return false;
  resetMirrorDirty();
  return true;
}

bool Presenter::faultCooldownActive() {
  if (!fault_cooldown_until_ms_) return false;
  if (static_cast<int32_t>(millis() - fault_cooldown_until_ms_) < 0) {
    return true;
  }
  fault_cooldown_until_ms_ = 0;
  return false;
}

void Presenter::noteFault(const PpaRuntime& runtime) {
  fault_cooldown_until_ms_ = millis() + kFaultCooldownMs;
  if (!fault_cooldown_until_ms_) fault_cooldown_until_ms_ = 1;
  if (runtime.note_fault) runtime.note_fault();
}

void Presenter::noteSuccess(const PpaRuntime& runtime) {
  fault_cooldown_until_ms_ = 0;
  if (runtime.note_success) runtime.note_success();
}

void Presenter::drainRefreshSignal() const {
  if (!refresh_done_) return;
  while (xSemaphoreTake(refresh_done_, 0) == pdTRUE) {
  }
}

bool Presenter::waitRefreshDone() const {
  if (!refresh_done_) return false;
  if (xSemaphoreTake(refresh_done_, pdMS_TO_TICKS(kRefreshTimeoutMs)) ==
      pdTRUE) {
    return true;
  }
  Serial.printf("[CameraDisplay/%s] DSI refresh callback timeout\n",
                config_.device_name ? config_.device_name : "P4");
  return false;
}

void Presenter::finishPendingSwap() {
  if (!refresh_pending_) return;
  // The refresh after the swap request is usually long over by the next
  // camera frame, so this rarely waits. It keeps the rule that nothing
  // writes into a framebuffer the panel may still scan.
  if (!waitRefreshDone()) {
    // The driver accepted the swap but did not confirm which framebuffer is
    // now scanned. Writing into the guessed inactive one could tear the live
    // picture, so restart with the pipeline quarantined.
    restartAfterDisplayTimeout(
        config_.device_name, "DSI framebuffer refresh", 0, 0,
        config_.panel_width, config_.panel_height, config_.panel_width, 0,
        kRefreshTimeoutMs);
  }
  refresh_pending_ = false;
}

[[noreturn]] void Presenter::restartAfterTimeout(
    int32_t x, int32_t y, int32_t w, int32_t h, int32_t source_stride,
    uint8_t rotation) const {
  p4_dsi_camera_presenter::restartAfterPpaTimeout(
      config_.device_name, "camera/full-frame PPA presentation", x, y, w, h,
      source_stride, rotation,
      config_.ppa_timeout_ms + config_.ppa_grace_ms);
}

bool Presenter::present(int32_t x, int32_t y, int32_t w, int32_t h,
                        int32_t source_stride, const uint16_t* data,
                        size_t data_size, bool byte_swap, uint8_t rotation,
                        const PpaRuntime& runtime) {
  // Full-screen frames own both framebuffers until endFullFrames().
  if (!ready_ || full_frames_ || !data || source_stride < w || h <= 0 ||
      (reinterpret_cast<uintptr_t>(data) & (kCacheLineSize - 1U)) != 0 ||
      !runtime.handle || !runtime.done || !runtime.async_ready ||
      runtime.reset_pending || runtime.cooldown_active ||
      faultCooldownActive()) {
    return false;
  }

  const size_t required_bytes =
      (static_cast<size_t>(h - 1) * source_stride + w) * sizeof(uint16_t);
  if (data_size < required_bytes) return false;

  const int32_t logical_w =
      config_.transform == Transform::Portrait90Or270
          ? config_.panel_height
          : config_.panel_width;
  const int32_t logical_h =
      config_.transform == Transform::Portrait90Or270
          ? config_.panel_width
          : config_.panel_height;
  if (!rectInside(x, y, w, h, logical_w, logical_h)) return false;

  int32_t dst_x = x;
  int32_t dst_y = y;
  int32_t dst_w = w;
  int32_t dst_h = h;
  ppa_srm_rotation_angle_t rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
  if (config_.transform == Transform::Portrait90Or270) {
    dst_w = h;
    dst_h = w;
    if (rotation & 0x02U) {
      dst_x = y;
      dst_y = logical_w - x - w;
      rotation_angle = PPA_SRM_ROTATION_ANGLE_90;
    } else {
      dst_x = logical_h - y - h;
      dst_y = x;
      rotation_angle = PPA_SRM_ROTATION_ANGLE_270;
    }
  } else if (rotation & 0x02U) {
    dst_x = logical_w - x - w;
    dst_y = logical_h - y - h;
    rotation_angle = PPA_SRM_ROTATION_ANGLE_180;
  }
  if (!rectInside(dst_x, dst_y, dst_w, dst_h, config_.panel_width,
                  config_.panel_height)) {
    return false;
  }

  // The previous frame's swap must be scanned before the now inactive
  // framebuffer is written again.
  finishPendingSwap();
  Dma2dArbiterGuard dma2d_guard(kDma2dLockTimeoutMs);
  if (!dma2d_guard.locked()) return false;
  const bool covers_panel = dst_x == 0 && dst_y == 0 &&
                            dst_w == config_.panel_width &&
                            dst_h == config_.panel_height;
  bool synced = begin(covers_panel);
  if (synced && covers_panel) {
    resetMirrorDirty();  // UI changes since the last frame are overwritten.
  } else if (synced) {
    synced = syncUiToInactive();
  }
  if (!synced) {
    Serial.printf("[CameraDisplay/%s] Framebuffer synchronization failed\n",
                  config_.device_name ? config_.device_name : "P4");
    noteFault(runtime);
    return false;
  }

  uint16_t* destination = inactiveFramebuffer();
  if (!destination || !syncCache(data, required_bytes, false)) {
    Serial.printf("[CameraDisplay/%s] PPA source cache sync failed\n",
                  config_.device_name ? config_.device_name : "P4");
    noteFault(runtime);
    return false;
  }

  ppa_srm_oper_config_t oper = {};
  oper.in.buffer = data;
  oper.in.pic_w = source_stride;
  oper.in.pic_h = h;
  oper.in.block_w = w;
  oper.in.block_h = h;
  oper.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  oper.out.buffer = destination;
  oper.out.buffer_size = framebufferBytes();
  oper.out.pic_w = config_.panel_width;
  oper.out.pic_h = config_.panel_height;
  oper.out.block_offset_x = dst_x;
  oper.out.block_offset_y = dst_y;
  oper.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  oper.rotation_angle = rotation_angle;
  oper.scale_x = 1.0f;
  oper.scale_y = 1.0f;
  oper.rgb_swap = false;
  oper.byte_swap = byte_swap;
  oper.mode = PPA_TRANS_MODE_NON_BLOCKING;
  oper.user_data = runtime.done;

  while (xSemaphoreTake(runtime.done, 0) == pdTRUE) {
  }
  const esp_err_t submit_err =
      ppa_do_scale_rotate_mirror(runtime.handle, &oper);
  if (submit_err != ESP_OK) {
    Serial.printf("[CameraDisplay/%s] PPA submit failed: %d\n",
                  config_.device_name ? config_.device_name : "P4",
                  static_cast<int>(submit_err));
    noteFault(runtime);
    return false;
  }

  bool completed =
      xSemaphoreTake(runtime.done, pdMS_TO_TICKS(config_.ppa_timeout_ms)) ==
      pdTRUE;
  if (!completed && config_.ppa_grace_ms > 0) {
    completed =
        xSemaphoreTake(runtime.done, pdMS_TO_TICKS(config_.ppa_grace_ms)) ==
        pdTRUE;
  }
  if (!completed) {
    // The IDF has no force-end operation for a wedged PPA SRM transaction.
    // Returning would release the DMA2D lease and let the caller recycle both
    // source and destination while hardware may still own them. Keep every
    // resource quarantined and make the reset explicit and diagnosable.
    dma2d_guard.detach();
    restartAfterTimeout(x, y, w, h, source_stride, rotation);
  }

  if (!syncFramebufferSpan(destination, dst_x, dst_y, dst_w, dst_h, true)) {
    Serial.printf("[CameraDisplay/%s] PPA output cache sync failed\n",
                  config_.device_name ? config_.device_name : "P4");
    noteFault(runtime);
    return false;
  }

  const esp_err_t swap_err = esp_lcd_panel_draw_bitmap(
      panel_, dst_x, dst_y, dst_x + dst_w, dst_y + dst_h, destination);
  if (swap_err != ESP_OK) {
    Serial.printf("[CameraDisplay/%s] DSI framebuffer swap failed: %d\n",
                  config_.device_name ? config_.device_name : "P4",
                  static_cast<int>(swap_err));
    noteFault(runtime);
    return false;
  }
  // The IDF refresh callback is a continuous VSYNC/frame-end signal, not a
  // one-shot completion owned by draw_bitmap(). Discard every boundary that
  // happened before or during the draw call; the next one after this point
  // confirms the new framebuffer. The UI loop does not wait for it here (up
  // to one refresh, about 15 ms at 68.6 Hz): UI writes go to the new
  // framebuffer at once, which the panel shows from that refresh on, and the
  // next present() or end() waits before the old one is written again.
  drainRefreshSignal();
  active_index_ ^= 1U;
  refresh_pending_ = true;
  noteSuccess(runtime);
  return true;
}

// The Bridge sends full frames in multiples of 16 (the JPEG blocks). The
// frame keeps the panel's width (the decoder writes whole framebuffer rows);
// a height like 600 becomes 592, centred, the rows around it black. The top
// row starts on a cache line, as the decoder's output must.
bool Presenter::fullFrameRows(int32_t& top, int32_t& rows) const {
  top = 0;
  rows = 0;
  if (config_.panel_width <= 0 || config_.panel_width % 16 != 0) return false;
  rows = config_.panel_height - config_.panel_height % 16;
  if (rows <= 0) return false;
  const size_t row_bytes = static_cast<size_t>(config_.panel_width) * sizeof(uint16_t);
  top = (config_.panel_height - rows) / 2;
  while (top > 0 && (static_cast<size_t>(top) * row_bytes) % kCacheLineSize != 0) --top;
  return true;
}

bool Presenter::fullFrameInfo(uint8_t rotation, uint16_t& width,
                              uint16_t& height, uint16_t& turn_cw) const {
  int32_t top = 0;
  int32_t rows = 0;
  if (!ready_ || !fullFrameRows(top, rows)) return false;
  width = static_cast<uint16_t>(config_.panel_width);
  height = static_cast<uint16_t>(rows);
  // present() turns frames by the PPA's counter-clockwise angle: 90 CCW is
  // 270 clockwise, 270 CCW is 90 clockwise.
  if (config_.transform == Transform::Portrait90Or270) {
    turn_cw = (rotation & 0x02U) ? 270 : 90;
  } else {
    turn_cw = (rotation & 0x02U) ? 180 : 0;
  }
  return true;
}

bool Presenter::swapTo(uint16_t* framebuffer) {
  const esp_err_t swap_err = esp_lcd_panel_draw_bitmap(
      panel_, 0, 0, config_.panel_width, config_.panel_height, framebuffer);
  if (swap_err != ESP_OK) {
    Serial.printf("[CameraDisplay/%s] DSI framebuffer swap failed: %d\n",
                  config_.device_name ? config_.device_name : "P4",
                  static_cast<int>(swap_err));
    return false;
  }
  // As in present(): the next refresh after this point shows the new one.
  drainRefreshSignal();
  active_index_ ^= 1U;
  refresh_pending_ = true;
  return true;
}

bool Presenter::beginFullFrames() {
  if (!ready_) return false;
  if (full_frames_) return true;
  endSlide(true);
  showHiddenUi();
  dropCopy();
  finishPendingSwap();
  uint16_t* active = activeFramebuffer();
  uint16_t* inactive = inactiveFramebuffer();
  const size_t bytes = framebufferBytes();
  if (!active || !inactive) return false;
  if (!ui_copy_) {
    ui_copy_ = static_cast<uint16_t*>(
        heap_caps_aligned_alloc(kCacheLineSize, bytes, MALLOC_CAP_SPIRAM));
  }
  if (!ui_copy_) {
    Serial.printf("[CameraDisplay/%s] Full screen: no memory for the UI copy\n",
                  config_.device_name ? config_.device_name : "P4");
    return false;
  }
  // The last picture in the full screen's place, or black, until the first
  // full frame: into the inactive framebuffer, written back, shown.
  int32_t top = 0;
  int32_t rows = 0;
  const size_t row_pixels = static_cast<size_t>(config_.panel_width);
  const bool painted = fullFrameRows(top, rows) && full_frame_paint::into(inactive + top * row_pixels);
  if (painted) {
    // The rows full frames do not cover.
    std::memset(inactive, 0, top * row_pixels * sizeof(uint16_t));
    std::memset(inactive + (top + rows) * row_pixels, 0,
                (config_.panel_height - top - rows) * row_pixels * sizeof(uint16_t));
  } else {
    std::memset(inactive, 0, bytes);
  }
  const bool shown = syncCache(inactive, bytes, false) && swapTo(inactive);
  bool ok = shown;
  // The UI is kept beside that (until b63 before it, 60 ms): nothing writes
  // into its framebuffer before the first full frame (acquireFullFrame()).
  if (ok && !startCopy(ui_copy_, active)) {
    // As the panel scans it, like begin() (PPA writes reach memory only).
    ok = syncCache(active, bytes, true);
    if (ok) std::memcpy(ui_copy_, active, bytes);
  }
  if (!ok) {
    heap_caps_free(ui_copy_);
    ui_copy_ = nullptr;
    // Nothing was written over the UI: it shows again.
    if (shown) {
      finishPendingSwap();
      swapTo(active);
    }
    return false;
  }
  double_buffer_active_ = true;
  resetMirrorDirty();
  full_frames_ = true;
  Serial.printf("[CameraDisplay/%s] Full screen: UI kept, %s\n",
                config_.device_name ? config_.device_name : "P4",
                painted ? "the last picture shown" : "screen black");
  return true;
}

uint16_t* Presenter::acquireFullFrame(size_t& bytes) {
  bytes = 0;
  int32_t top = 0;
  int32_t rows = 0;
  if (!ready_ || !full_frames_ || !fullFrameRows(top, rows)) return nullptr;
  // The decoder may only write a framebuffer the panel no longer scans, and
  // whose UI is kept.
  if (!settleCopy()) return nullptr;
  finishPendingSwap();
  uint16_t* framebuffer = inactiveFramebuffer();
  if (!framebuffer) return nullptr;
  // The rows the frame does not cover stay black (this framebuffer may
  // still hold the UI there).
  const size_t row_pixels = static_cast<size_t>(config_.panel_width);
  const int32_t bottom = top + rows;
  if (top > 0) {
    std::memset(framebuffer, 0, static_cast<size_t>(top) * row_pixels * sizeof(uint16_t));
  }
  if (bottom < config_.panel_height) {
    std::memset(framebuffer + static_cast<size_t>(bottom) * row_pixels, 0,
                static_cast<size_t>(config_.panel_height - bottom) * row_pixels * sizeof(uint16_t));
  }
  if ((top > 0 || bottom < config_.panel_height) &&
      !syncCache(framebuffer, framebufferBytes(), false)) {
    return nullptr;
  }
  bytes = static_cast<size_t>(rows) * row_pixels * sizeof(uint16_t);
  return framebuffer + static_cast<size_t>(top) * row_pixels;
}

bool Presenter::submitFullFrame() {
  if (!ready_ || !full_frames_) return false;
  uint16_t* frame = inactiveFramebuffer();
  // The decoder wrote memory: no stale CPU line may stand for its pixels.
  if (!frame || !syncCache(frame, framebufferBytes(), true)) return false;
  return swapTo(frame);
}

void Presenter::endFullFrames() {
  if (!full_frames_) return;
  full_frames_ = false;
  settleCopy();
  finishPendingSwap();
  uint16_t* inactive = inactiveFramebuffer();
  if (ui_copy_ && inactive) {
    std::memcpy(inactive, ui_copy_, framebufferBytes());
    full_frame_paint::into(inactive);
    if (syncCache(inactive, framebufferBytes(), false)) swapTo(inactive);
  }
  heap_caps_free(ui_copy_);
  ui_copy_ = nullptr;
  // The other framebuffer still holds the last video frame: a later camera
  // frame starts over with a whole copy of the UI (begin()).
  double_buffer_active_ = false;
  resetMirrorDirty();
  Serial.printf("[CameraDisplay/%s] Full screen ended: UI back\n",
                config_.device_name ? config_.device_name : "P4");
}

void Presenter::end() {
  // A stream stopping under the full screen leaves it to endFullFrames().
  if (full_frames_ || !double_buffer_active_) return;
  dropCopy();
  finishPendingSwap();
  double_buffer_active_ = false;
  resetMirrorDirty();
  Serial.printf("[CameraDisplay/%s] DSI double buffering ended; fb%u remains active\n",
                config_.device_name ? config_.device_name : "P4",
                static_cast<unsigned>(active_index_));
}

}  // namespace p4_dsi_camera_presenter

#endif  // CONFIG_IDF_TARGET_ESP32P4

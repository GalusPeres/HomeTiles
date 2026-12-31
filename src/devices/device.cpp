#include "src/devices/device.h"

#include "src/devices/common/full_frame_paint.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S31)
#include <esp_cache.h>
#endif

#if defined(DEVICE_P4_IDF_DSI)
#include "src/devices/common/p4_dsi_camera_presenter.h"
#endif

#if defined(DEVICE_ESP32_S3_RGB_480) || defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7_FAMILY)
#define S3_STORAGE_GUARD 1
#include "src/core/diagnostics/crash_log.h"
#include "src/devices/common/rgb_full_frames.h"
#include "src/devices/common/rgb_pause.h"
#include "src/devices/common/rgb_stream_check.h"
#include "src/devices/common/storage_guard.h"
#else
#define S3_STORAGE_GUARD 0
#endif

namespace Device {

namespace {

bool g_sd_ready_cached = false;
// A failed mount is final until the next restart, on every board (the Guition
// V2 did so first, issue #55). Without it a board without a card tried again
// for every caller that asks for the card, Web Admin pages and the
// screensaver among them: a power reset and several mount attempts that held
// the caller about one second each time (issue #148 log), and on the P4
// boards a failed mount's cleanup touches the SDMMC host that the Wi-Fi link
// shares.
bool g_sd_mount_failed = false;

// Takes the result the device just reported into g_sd_ready_cached.
bool keep_sd_result() {
  if (!g_sd_ready_cached && !g_sd_mount_failed) {
    g_sd_mount_failed = true;
    Serial.printf("[Device/%s] SD card stays unavailable until restart\n",
                  kProfile.display_name);
  }
  return g_sd_ready_cached;
}

}  // namespace

const Profile& profile() {
  return kProfile;
}

const char* displayName() {
  return kProfile.display_name;
}

bool init() {
  return DeviceImpl::init();
}

#if S3_STORAGE_GUARD
namespace {

RgbStreamCheck g_stream_check;

// Once per loop pass: a panel that gets no picture any more gets it started
// anew (rgb_stream_check.h).
void service_panel_stream() {
  const rgb_pause::Panel& panel = rgb_pause::g_panel;
  if (!panel.frames || !panel.revive) return;
  const uint32_t frames = *panel.frames;
  const bool unsure = panel.unsure && panel.unsure();
  if (!g_stream_check.lost(frames, unsure, millis())) return;
  const uint32_t clock = LCD_CAM.lcd_clock.lcd_clk_sel;
  const bool started = panel.revive();
  char line[160];
  snprintf(line, sizeof(line), "%s for %lu ms after %lu frames, clock source %lu; started anew, try %u: %s",
           unsure ? "Nobody saw the picture start again" : "The panel got no picture",
           static_cast<unsigned long>(g_stream_check.still_ms()), static_cast<unsigned long>(frames),
           static_cast<unsigned long>(clock), static_cast<unsigned>(g_stream_check.tries()), started ? "ok" : "failed");
  Serial.printf("[Display/S3] %s\n", line);
  // For a panel nobody listens to. Once per run is enough.
  static bool reported = false;
  if (!reported) {
    reported = true;
    CrashLog::appendPanelStreamReport(line);
  }
}

}  // namespace
#endif

void update() {
  DeviceImpl::update();
#if S3_STORAGE_GUARD
  service_panel_stream();
#endif
}

void displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h,
                       const uint16_t* data) {
  DeviceImpl::displayPushPixels(x, y, w, h, data);
}

void displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h,
                          const uint16_t* data) {
  DeviceImpl::displayPushPixelsDMA(x, y, w, h, data);
}

bool displayTryFullFramePreview(int32_t x, int32_t y, int32_t w, int32_t h,
                                int32_t source_stride,
                                const uint16_t* data, size_t data_size,
                                bool byte_swap) {
  return DeviceImpl::displayTryFullFramePreview(
      x, y, w, h, source_stride, data, data_size, byte_swap);
}

void displayEndFullFramePreview() {
#if defined(DEVICE_P4_IDF_DSI) || defined(DEVICE_WAVESHARE_4B) || defined(DEVICE_AVATTO_HA_XS01)
  DeviceImpl::displayEndFullFramePreview();
#endif
}

void displayPrepareFramePreview() {
#if defined(DEVICE_P4_IDF_DSI)
  p4_dsi_camera_presenter::prepareStream();
#endif
}

// Camera full screen (#65): every ESP32-P4 panel and the ESP32-S31's, below the
// ESP32-S3's.
#if defined(DEVICE_P4_IDF_DSI) || defined(DEVICE_M5STACKS_TAB5) || defined(DEVICE_WAVESHARE_4B) || \
    defined(DEVICE_AVATTO_HA_XS01) || defined(DEVICE_GUITION_JC1060F570C)
bool displayFullFrameInfo(uint16_t& width, uint16_t& height, uint16_t& turn_cw) {
  return DeviceImpl::displayFullFrameInfo(width, height, turn_cw);
}
bool displayBeginFullFrames(bool keep_shown) {
  full_frame_paint::g_keep = keep_shown;
  const bool begun = DeviceImpl::displayBeginFullFrames();
  full_frame_paint::g_keep = false;
  return begun;
}
bool displayPaintFullFrame(void (*paint)(uint16_t*, void*), void* context) {
  size_t bytes = 0;
  uint16_t* const frame = DeviceImpl::displayAcquireFullFrame(bytes);
  if (!frame || !paint) return false;
  paint(frame, context);
  // Into memory, where the decoder would have written it.
  if (esp_cache_msync(frame, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED) != ESP_OK) return false;
  return DeviceImpl::displaySubmitFullFrame();
}
void displayReadyUi() {
#if defined(DEVICE_P4_IDF_DSI)
  p4_dsi_camera_presenter::readyUi();
#endif
}
uint16_t* displayAcquireFullFrame(size_t& bytes) {
  return DeviceImpl::displayAcquireFullFrame(bytes);
}
bool displaySubmitFullFrame() { return DeviceImpl::displaySubmitFullFrame(); }
void displayEndFullFrames(void (*paint)(uint16_t*, void*), void* context) {
  full_frame_paint::g_paint = paint;
  full_frame_paint::g_context = context;
  DeviceImpl::displayEndFullFrames();
  full_frame_paint::g_paint = nullptr;
}
#elif defined(DEVICE_ESP32_S3_RGB_480)
// The S3 panels: the video in both framebuffers, no copy of the UI to put back
// (rgb_full_frames.h). Every board gives its framebuffers there.
bool displayFullFrameInfo(uint16_t& width, uint16_t& height, uint16_t& turn_cw) {
  return rgb_full_frames::info(width, height, turn_cw);
}
bool displayBeginFullFrames(bool keep_shown) { return rgb_full_frames::begin(keep_shown); }
bool displayPaintFullFrame(void (*paint)(uint16_t*, void*), void* context) {
  size_t bytes = 0;
  uint16_t* const frame = rgb_full_frames::acquire(bytes);
  if (!frame || !paint) return false;
  // Painted faster than the panel reads: only behind the whole frame.
  rgb_full_frames::let_pass(rgb_full_frames::kWholeFrame);
  paint(frame, context);
  return rgb_full_frames::submit();
}
void displayReadyUi() {}
uint16_t* displayAcquireFullFrame(size_t& bytes) { return rgb_full_frames::acquire(bytes); }
bool displaySubmitFullFrame() { return rgb_full_frames::submit(); }
void displayEndFullFrames(void (*)(uint16_t*, void*), void*) { rgb_full_frames::end(); }
#else
bool displayFullFrameInfo(uint16_t&, uint16_t&, uint16_t&) { return false; }
bool displayBeginFullFrames(bool) { return false; }
bool displayPaintFullFrame(void (*)(uint16_t*, void*), void*) { return false; }
void displayReadyUi() {}
uint16_t* displayAcquireFullFrame(size_t& bytes) {
  bytes = 0;
  return nullptr;
}
bool displaySubmitFullFrame() { return false; }
void displayEndFullFrames(void (*)(uint16_t*, void*), void*) {}
#endif

bool ppaCooldownActive() {
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_X) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) || \
    defined(DEVICE_GUITION_JC1060P470C_FAMILY) || \
    defined(DEVICE_GUITION_JC4880P443_PORTRAIT) || \
    defined(DEVICE_GUITION_JC8012P4A1) || \
    defined(DEVICE_GUITION_JC8012P4A1_V2)
  return DeviceImpl::ppaCooldownActive();
#else
  return false;
#endif
}

void displayWaitDMA() {
  DeviceImpl::displayWaitDMA();
}

void displayWaitFrameStart() {
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_8)
  DeviceImpl::displayWaitFrameStart();
#endif
}

void displayFillScreen(uint16_t color) {
  DeviceImpl::displayFillScreen(color);
}

void displaySetRotation(uint8_t rotation) {
  DeviceImpl::displaySetRotation(rotation);
}

void displaySetUpright(bool upright) {
#if defined(DEVICE_GUITION_JC8012P4A1) || defined(DEVICE_GUITION_JC8012P4A1_V2) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) || defined(DEVICE_WAVESHARE_TOUCH_LCD_7) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_8) || defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) || \
    defined(DEVICE_M5STACKS_TAB5) || defined(DEVICE_ELECROW_CROWPANEL_10_1) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) || \
    defined(DEVICE_GUITION_JC1060P470C_FAMILY) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) || defined(DEVICE_GUITION_JC4880P443_PORTRAIT) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_5) || defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7_FAMILY) || \
    defined(DEVICE_LINUX)
  DeviceImpl::displaySetUpright(upright);
#else
  (void)upright;
#endif
}

void setBrightness(uint8_t value) {
  DeviceImpl::setBrightness(value);
}

uint8_t getBrightness() {
  return DeviceImpl::getBrightness();
}

bool getTouch(int16_t& x, int16_t& y) {
  return DeviceImpl::getTouch(x, y);
}

void displaySleep() {
  DeviceImpl::displaySleep();
}

void displayWake() {
  DeviceImpl::displayWake();
}

void displayWakeDark() {
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_X) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) || \
    defined(DEVICE_M5STACKS_TAB5) || \
    defined(DEVICE_GUITION_JC8012P4A1_FAMILY) || \
    defined(DEVICE_GUITION_JC1060P470C_FAMILY) || \
    defined(DEVICE_GUITION_JC4880P443_PORTRAIT) || \
    defined(DEVICE_ESP32_S3_RGB_480)
  DeviceImpl::displayWakeDark();
#else
  DeviceImpl::displayWake();
  DeviceImpl::setBrightness(0);
#endif
}

void displayPowerSaveOn() {
  DeviceImpl::displayPowerSaveOn();
}

void displayPowerSaveOff() {
  DeviceImpl::displayPowerSaveOff();
}

void displayWaitDisplay() {
  DeviceImpl::displayWaitDisplay();
}

void prepareForRestart() {
  DeviceImpl::prepareForRestart();
}

void displayUpdateCheckGuardBegin() {
#if defined(DEVICE_GUITION_ESP32_4848S040) || defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) || defined(DEVICE_PANLEE_ZX3D95CE01S)
  DeviceImpl::displayUpdateCheckGuardBegin();
#endif
}

void displayUpdateCheckGuardEnd() {
#if defined(DEVICE_GUITION_ESP32_4848S040) || defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) || defined(DEVICE_PANLEE_ZX3D95CE01S)
  DeviceImpl::displayUpdateCheckGuardEnd();
#endif
}

bool initSDCard() {
  if (g_sd_mount_failed) return false;
  g_sd_ready_cached = DeviceImpl::initSDCard();
  return keep_sd_result();
}

bool storageReady() {
  return DeviceImpl::storageReady();
}

fs::FS& storageFS() {
  return DeviceImpl::storageFS();
}

#if S3_STORAGE_GUARD
namespace {

struct GuardedPanel {
  static bool pause() { return rgb_pause::begin(); }
  static bool resume() {
    uint32_t stood_us = 0;
    const bool goes_on = rgb_pause::end(stood_us);
    Serial.printf("[Display/S3] The pixel clock stood still for %lu us: %s\n", static_cast<unsigned long>(stood_us),
                  goes_on ? "the picture goes on" : "no good on this panel, settings are written behind a dark screen until the restart");
    return goes_on;
  }
  static bool pace() { return rgb_pause::pace_begin(); }
  static bool unpace() {
    rgb_pause::Paced paced;
    const bool well = rgb_pause::pace_end(paced);
    Serial.printf("[Display/S3] Files written in %lu ms, the pixel clock stood still %lu times for %lu us at most, %lu ms in all: %s\n",
                  static_cast<unsigned long>(paced.took_ms), static_cast<unsigned long>(paced.pauses),
                  static_cast<unsigned long>(paced.longest_us), static_cast<unsigned long>(paced.stood_us / 1000U),
                  well ? "the picture goes on" : "no good on this panel, written behind a dark screen until the restart");
    return well;
  }
  static void darken() { DeviceImpl::storageWriteBegin(); }
  static void lighten() { DeviceImpl::storageWriteEnd(); }
};
using S3StorageGuard = StorageGuard<GuardedPanel>;
S3StorageGuard g_storage_guard;

}  // namespace
#endif

void storageWriteBegin(StorageWrite kind) {
#if S3_STORAGE_GUARD
  g_storage_guard.begin(kind == StorageWrite::Brief        ? S3StorageGuard::Kind::Brief
                        : kind == StorageWrite::SmallFiles ? S3StorageGuard::Kind::Paced
                                                           : S3StorageGuard::Kind::Long);
#else
  (void)kind;
#endif
}

void storageWriteEnd() {
#if S3_STORAGE_GUARD
  g_storage_guard.end();
#endif
}

bool sdReady() {
  if (g_sd_mount_failed) return false;
  g_sd_ready_cached = DeviceImpl::sdReady();
  return keep_sd_result();
}

bool sdReadyCached() {
  return g_sd_ready_cached;
}

bool sdWritable() {
#if defined(DEVICE_GUITION_JC1060P470C_FAMILY)
  // A read-only card is no failed mount, so only the final state is checked.
  if (g_sd_mount_failed) return false;
  const bool writable = DeviceImpl::sdWritable();
  if (writable) g_sd_ready_cached = true;
  return writable;
#else
  return sdReady();
#endif
}

fs::FS& sdFS() {
  return DeviceImpl::sdFS();
}

bool suspendSDCardForNetworkTransition() {
  const bool suspended = DeviceImpl::suspendSDCardForNetworkTransition();
  // The storage backend is unavailable throughout the transition even when
  // there was no mounted card to suspend.
  g_sd_ready_cached = false;
  return suspended;
}

bool resumeSDCardAfterNetworkTransition() {
  // Only a mounted card is suspended, so the card has not failed before.
  g_sd_ready_cached = DeviceImpl::resumeSDCardAfterNetworkTransition();
  return keep_sd_result();
}

bool initLittleFS() {
  return DeviceImpl::initLittleFS();
}

void migrateStorageFromSD() {
  DeviceImpl::migrateStorageFromSD();
}

uint8_t normalizeRotationQuarterTurns(uint8_t rotation) {
  rotation &= 0x03;
  if (kRotationStepMode == RotationStepMode::FlipOnly) {
    return (rotation & 0x02);
  }
  return rotation;
}

bool supportsQuarterTurnRotation() {
  return kRotationStepMode == RotationStepMode::QuarterTurns;
}

}  // namespace Device

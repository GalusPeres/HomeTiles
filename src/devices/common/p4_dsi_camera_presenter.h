#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <driver/ppa.h>
#include <esp_lcd_panel_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_engine.h"
#include "src/ui/navigation/card_grow.h"
#include "src/ui/navigation/page_way.h"

namespace p4_dsi_camera_presenter {

enum class Transform : uint8_t {
  Native0Or180,
  Portrait90Or270,
};

struct Config {
  int32_t panel_width;
  int32_t panel_height;
  Transform transform;
  uint32_t ppa_timeout_ms;
  uint32_t ppa_grace_ms;
  const char* device_name;
};

struct PpaRuntime {
  ppa_client_handle_t handle;
  SemaphoreHandle_t done;
  bool async_ready;
  bool reset_pending;
  bool cooldown_active;
  void (*note_fault)();
  void (*note_success)();
};

// A submitted PPA operation cannot be cancelled safely in IDF 5.5. Keep the
// caller's detached DMA2D lease held, persist the exact operation and restart
// without touching the panel again.
[[noreturn]] void restartAfterPpaTimeout(
    const char* device_name, const char* operation, int32_t x, int32_t y,
    int32_t w, int32_t h, int32_t source_stride, uint8_t rotation,
    uint32_t waited_ms);

[[noreturn]] void restartAfterDisplayTimeout(
    const char* device_name, const char* operation, int32_t x, int32_t y,
    int32_t w, int32_t h, int32_t source_stride, uint8_t rotation,
    uint32_t waited_ms);

// Shared tear-free presenter for native ESP-IDF DSI panels. Panel controller
// setup, timings, touch and backlight remain entirely device-owned.
class Presenter {
 public:
  bool init(const Config& config, esp_lcd_panel_handle_t panel,
            SemaphoreHandle_t refresh_done, uint16_t* framebuffer0,
            uint16_t* framebuffer1);

  uint16_t* activeFramebuffer() const;
  bool active() const { return double_buffer_active_; }
  // The turned layout (grid_layout::turned()): the UI and the camera frames
  // take the other transform than the driver's own: without the quarter turn
  // on a panel upright by itself, with one on a landscape panel (JC1060,
  // Waveshare 7B upright) and on the JC4880 in landscape.
  void setUpright(bool upright);
  bool upright() const { return upright_; }
  // An upright UI area straight into the active framebuffer (rotation 2:
  // turned by 180 into the mirrored place), written back for the scan-out.
  bool drawUpright(int32_t x, int32_t y, int32_t w, int32_t h,
                   const uint16_t* data, uint8_t rotation);
  // A board may time drawUpright's writes against the panel's read-out
  // (p4_dsi_refresh_sync.h): before gets the framebuffer rows about to be
  // written, after the rows and the time copy and write-back took. Unset, a
  // write goes out at once.
  using BeforeWrite = void (*)(int32_t first_row, int32_t rows);
  using AfterWrite = void (*)(int32_t rows, uint32_t copy_us);
  void setWriteTiming(BeforeWrite before, AfterWrite after) {
    before_write_ = before;
    after_write_ = after;
  }

  // One whole UI frame drawn out of sight and shown at once (the S3 RGB
  // panels' displayBeginAtomicFrame): from beginHiddenUi() on every UI write
  // lands in the framebuffer the panel does not read, showHiddenUi() makes the
  // panel read that one from its next refresh on. The caller redraws the whole
  // screen in between; nothing is copied over. False while a camera stream or
  // the camera full screen owns the second framebuffer: the frame is then
  // drawn into the shown one as before.
  bool beginHiddenUi();
  bool showHiddenUi();
  bool hiddenUi() const { return hidden_ui_; }

  // A page that comes in (p4_dsi_page_slide.h): the UI draws it into the
  // hidden framebuffer while the panel moves both. The first `strip` pixels
  // that show of it are cleared to `background`, they are seen before the page
  // is drawn. A page that is pushed off Home gets a line of `edge` at its rim.
  // endSlide(true): the new page stays; false: the panel shows the
  // old framebuffer again and the UI, still hidden, is drawn anew by the
  // caller. `head`: the height of the head that stays. initSlides(): once, after
  // the panel runs (p4_dsi_slide_engine.h).
  bool initSlides();
  // Nothing but the UI is on show, and nobody draws into the other framebuffer.
  bool uiAlone() const { return !double_buffer_active_ && !full_frames_ && !hidden_ui_ && !sliding_; }
  bool slideReady(PageWay way, p4_dsi_slide_engine::Turn turn) const;
  bool beginSlide(PageWay way, p4_dsi_slide_engine::Turn turn, int32_t head, int32_t strip, uint16_t background, uint16_t edge);
  void endSlide(bool forward);
  bool sliding() const { return sliding_; }

  // A card that opens or closes (card_grow.h), in the UI's coordinates. From
  // beginCard() on the UI draws out of sight: `redraw` anew, the rest is
  // copied beside it. A drawing outside `redraw` waits with waitCard() before.
  // runCard(), once it is drawn, lets the panel uncover the card; it ends with
  // endSlide(true). Ended before it was drawn, the UI goes on in the
  // shown framebuffer.
  bool cardReady() const;
  bool beginCard(const card_grow::Card& card, uint8_t rotation, card_grow::Rect& redraw);
  void waitCard();
  bool runCard();

  // Call after a normal UI write into activeFramebuffer(). PPA writers must
  // set ppa_writer so cached CPU lines cannot later overwrite the DMA result.
  bool noteUiWrite(int32_t x, int32_t y, int32_t w, int32_t h,
                   bool ppa_writer);

  bool present(int32_t x, int32_t y, int32_t w, int32_t h,
               int32_t source_stride, const uint16_t* data,
               size_t data_size, bool byte_swap, uint8_t rotation,
               const PpaRuntime& runtime);

  // Camera full screen (#65): frames that already have the panel's size and
  // orientation go straight from the JPEG decoder into the inactive
  // framebuffer and are swapped in, without the PPA. fullFrameInfo gives that
  // size and the clockwise turn the Bridge applies (the PPA's turn for this
  // rotation). beginFullFrames keeps a copy of the UI shown now, which stays on
  // screen until the first full frame or turns black (full_frame_paint.h);
  // endFullFrames puts the copy back at once, sooner after readyUi(), which
  // copies it beside. LVGL must not draw in between.
  bool fullFrameInfo(uint8_t rotation, uint16_t& width, uint16_t& height,
                     uint16_t& turn_cw) const;
  bool beginFullFrames();
  // Where the decoder may write the next frame (nullptr: nowhere) and the
  // frame's size in bytes; a frame lower than the panel sits centred in black.
  uint16_t* acquireFullFrame(size_t& bytes);
  bool submitFullFrame();
  void readyUi();
  void endFullFrames();
  bool fullFramesActive() const { return full_frames_; }

  // A stream was asked for and its first picture is on the way: the second
  // framebuffer gets the UI now, beside everything else (p4_frame_copier.h).
  // Until b63 the first picture waited for that copy, 80 of its 100 ms in the
  // loop (V2). UI writes go on meanwhile and are copied again with the
  // picture. end() takes it back.
  void prepare();

  void end();

 private:
  // Copies one framebuffer's worth beside the UI. `to` is not read or written
  // by anyone else until settleCopy().
  bool startCopy(uint16_t* to, const uint16_t* from);
  // Until that copy is complete, done by the CPU where the DMA did not.
  bool settleCopy();
  // Ends it unfinished: what it was for is over.
  void dropCopy();
  // covers_panel: the frame about to be presented fills the whole panel, so
  // the inactive framebuffer needs no copy of the active one first.
  bool begin(bool covers_panel);
  bool syncUiToInactive();
  bool faultCooldownActive();
  void noteFault(const PpaRuntime& runtime);
  void noteSuccess(const PpaRuntime& runtime);
  void resetMirrorDirty();
  void markMirrorDirty(int32_t x, int32_t y, int32_t w, int32_t h);
  uint16_t* inactiveFramebuffer() const;
  size_t framebufferBytes() const;
  bool syncCache(const void* data, size_t bytes, bool memory_to_cache) const;
  bool syncFramebufferSpan(uint16_t* framebuffer, int32_t x, int32_t y,
                           int32_t w, int32_t h,
                           bool memory_to_cache) const;
  bool flushFramebufferRect(const uint16_t* framebuffer, int32_t x,
                            int32_t y, int32_t w, int32_t h) const;
  void drainRefreshSignal() const;
  bool waitRefreshDone() const;
  void finishPendingSwap();
  [[noreturn]] void restartAfterTimeout(int32_t x, int32_t y, int32_t w,
                                        int32_t h, int32_t source_stride,
                                        uint8_t rotation) const;

  Config config_{};
  // The driver's own transform (init()); a turned layout takes the other.
  Transform own_transform_ = Transform::Portrait90Or270;
  bool upright_ = false;
  // Every board waits for the panel's read-out (p4_dsi_readout.h).
  BeforeWrite before_write_ = p4_dsi_readout::beforeWrite;
  AfterWrite after_write_ = p4_dsi_readout::afterWrite;
  esp_lcd_panel_handle_t panel_ = nullptr;
  SemaphoreHandle_t refresh_done_ = nullptr;
  uint16_t* framebuffers_[2] = {nullptr, nullptr};
  uint8_t active_index_ = 0;
  bool ready_ = false;
  bool double_buffer_active_ = false;
  // A swap was requested but the panel may still scan the previous (now
  // inactive) framebuffer until its next refresh. Nothing writes into the
  // inactive framebuffer before finishPendingSwap() confirmed that refresh.
  bool refresh_pending_ = false;
  bool mirror_dirty_ = false;
  int32_t dirty_x1_ = 0;
  int32_t dirty_y1_ = 0;
  int32_t dirty_x2_ = 0;
  int32_t dirty_y2_ = 0;
  uint32_t fault_cooldown_until_ms_ = 0;
  bool swapTo(uint16_t* framebuffer);
  p4_dsi_slide_engine::Surface slideSurface() const;
  // Where a full frame lands: its first row and its rows (multiples of 16).
  bool fullFrameRows(int32_t& top, int32_t& rows) const;
  bool full_frames_ = false;
  // activeFramebuffer() is the one out of sight until showHiddenUi().
  bool hidden_ui_ = false;
  struct Card {
    bool active = false;
    bool drawn = false;
    bool flipped = false;
    card_grow::Card card;
  } card_;
  // showHiddenUi() waits for endSlide().
  bool sliding_ = false;
  uint16_t* ui_copy_ = nullptr;
  // The copy under way (startCopy()).
  uint16_t* copy_to_ = nullptr;
  const uint16_t* copy_from_ = nullptr;
};

// The board's one presenter: prepare() for a stream that was started.
void prepareStream();
// And readyUi(), before the full screen ends.
void readyUi();

}  // namespace p4_dsi_camera_presenter

#endif  // CONFIG_IDF_TARGET_ESP32P4

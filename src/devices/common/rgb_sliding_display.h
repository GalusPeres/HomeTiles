#pragma once

#include "src/devices/device_select.h"
#include "src/devices/page_slide_select.h"

#if defined(DEVICE_ESP32_S3_RGB_480)

#include <Arduino_GFX_Library.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_private/periph_ctrl.h>
#include <esp_timer.h>
#include <hal/lcd_ll.h>
#include <rom/cache.h>

#include "src/core/diagnostics/crash_log.h"
#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/changed_copy.h"
#include "src/devices/common/display_slide.h"
#include "src/devices/common/rgb_full_frames.h"
#include "src/devices/common/rgb_list_ring.h"
#include "src/devices/common/rgb_page_slide.h"
#include "src/devices/common/rgb_panel_dma.h"
#include "src/devices/common/rgb_pause.h"
#include "src/devices/common/rgb_place.h"
#include "src/devices/common/rgb_readout.h"
#include "src/devices/common/rgb_scanout_watch.h"
#include "src/devices/common/rgb_stream_start.h"
#include "src/devices/common/turned_copy.h"

// What every ESP32-S3 RGB panel with two framebuffers in PSRAM has in common:
// the page that follows the finger (rgb_page_slide.h) and the watch over the
// picture (rgb_scanout_watch.h, rgb_place.h). A board's display class derives from it, says
// how its stream runs (streamIs) and calls frameEnded(), serviceStream() and
// stopStream() at the places below; everything else is here, once. So is the
// way of a drawn band into the framebuffer (push).
class RgbSlidingDisplay : public Arduino_RGB_Display {
 public:
  using Arduino_RGB_Display::Arduino_RGB_Display;

  bool slideReady() const {
    return panel_handle_ && !atomic_pending_ && !storage_transition_ && !sliding_ && !slide_off_ && !rgb_full_frames::active() &&
           (_rotation == 0 || _rotation == 2) && rgb_page_slide::ready();
  }

  // The UI draws the page into the other framebuffer while the panel moves
  // both. The first `strip` pixels that come in show before it is drawn.
  // A page that is pushed off the new one gets a line of `edge` at its rim.
  bool beginSlide(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
    if (!slideReady() || strip < 0 || head < 0 || strip > _fb_width || strip + head > _fb_height) return false;
    // A list instead of a page: the second framebuffer is not needed.
    if (const display_slide::ListWindow* window = display_slide::list_window()) {
      sliding_ = rgb_list_ring::begin({active_index_, _fb_width, _fb_height, _rotation == 2}, *window);
      if (sliding_) ++since_right_.lists;
      return sliding_;
    }
    int32_t x = 0, y = head, w = _fb_width, h = _fb_height - head;
    switch (way) {
      case PageWay::FromRight:
      case PageWay::OffRight: w = strip; break;
      case PageWay::FromLeft:
      case PageWay::OffLeft: w = strip; x = _fb_width - strip; break;
      // It lies still under the page that is pushed away.
      case PageWay::FromBelow: h = strip; y = _fb_height - strip; break;
      case PageWay::FromAbove: h = strip; break;
    }
    const bool flipped = _rotation == 2;
    if (flipped) {
      x = _fb_width - x - w;
      y = _fb_height - y - h;
    }
    const uint8_t incoming = active_index_ ^ 1U;
    if (w > 0 && h > 0) {
      uint16_t* const first = framebuffers_[incoming] + static_cast<size_t>(y) * _fb_width;
      for (int32_t row = 0; row < h; ++row) {
        uint16_t* const pixel = first + static_cast<size_t>(row) * _fb_width + x;
        for (int32_t i = 0; i < w; ++i) pixel[i] = background;
      }
      Cache_WriteBack_Addr(reinterpret_cast<uint32_t>(first), static_cast<uint32_t>(_fb_width * h * 2));
    }
    if (way_is_upright(way)) {
      constexpr int32_t kLine = 2;
      const int32_t rim = way == PageWay::FromBelow ? _fb_height - kLine : head;
      uint16_t* const line = framebuffers_[active_index_] + static_cast<size_t>(flipped ? _fb_height - rim - kLine : rim) * _fb_width;
      for (int32_t i = 0; i < kLine * _fb_width; ++i) line[i] = edge;
      Cache_WriteBack_Addr(reinterpret_cast<uint32_t>(line), static_cast<uint32_t>(kLine * _fb_width * 2));
    } else if (way_uncovers(way)) {
      // The side it leaves with, on the panel.
      constexpr int32_t kLine = 2;
      const int32_t side = way_goes_left(way) != flipped ? _fb_width - kLine : 0;
      uint16_t* const first = framebuffers_[active_index_] + static_cast<size_t>(flipped ? 0 : head) * _fb_width;
      for (int32_t row = 0; row < _fb_height - head; ++row) {
        for (int32_t i = 0; i < kLine; ++i) first[static_cast<size_t>(row) * _fb_width + side + i] = edge;
      }
      Cache_WriteBack_Addr(reinterpret_cast<uint32_t>(first), static_cast<uint32_t>(_fb_width * (_fb_height - head) * 2));
    }
    rgb_page_slide::Start start;
    start.from = active_index_;
    start.way = way;
    start.flipped = flipped;
    start.head = head;
    start.strip = strip;
    if (!rgb_page_slide::begin(start)) return false;
    sliding_ = true;
    ++since_right_.pages;
    // Without a page that comes the UI goes on in the one on show.
    if (display_slide::only_pulled()) return true;
    pending_index_ = incoming;
    if (pending_index_ == 0) canonical_fb0_valid_ = false;
    _framebuffer = framebuffers_[pending_index_];
    return true;
  }

  // forward: the page that came in stays. Otherwise the panel shows the old
  // framebuffer again and the UI draws into that one, the same page anew.
  // Before anything else gets the framebuffers: a frame drawn out of sight, a
  // flash write.
  void endSlide(bool forward) {
    if (!sliding_) return;
    sliding_ = false;
    if (display_slide::only_pulled()) forward = false;
    if (forward) {
      flush(true);
      const esp_err_t err = esp_lcd_panel_draw_bitmap(panel_handle_, 0, 0, _fb_width, _fb_height, framebuffers_[pending_index_]);
      if (err != ESP_OK) {
        Serial.printf("[Slide/S3] The driver kept its framebuffer: %s\n", esp_err_to_name(err));
        forward = false;
      }
    }
    rgb_page_slide::end(forward);
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
    logTrace();
#endif
    if (forward) active_index_ = pending_index_;
    canonical_fb0_valid_ = active_index_ == 0;
    _framebuffer = framebuffers_[active_index_];
    slide_ended_ms_ = millis() | 1U;
  }

  bool sliding() const { return sliding_; }

  // A band LVGL has drawn. The graph's cursor under a finger goes in whole,
  // between two passes of the read-out (rgb_readout.h). Only what is different
  // is written, straight (changed_copy.h) or turned by 180 degrees
  // (turned_copy.h); quarter turns are the library's.
  void push(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
    rgb_readout::beforeWrite(_rotation == 2 ? _fb_height - y - h : y, h, w * h);
    const uint32_t started_us = micros();
    if (!pushChanged(x, y, w, h, data)) {
      draw16bitRGBBitmap(static_cast<int16_t>(x), static_cast<int16_t>(y), const_cast<uint16_t*>(data), static_cast<int16_t>(w),
                         static_cast<int16_t>(h));
    }
    rgb_readout::afterWrite(w * h, micros() - started_us);
  }

  // Framebuffer 0 holds the picture and is shown, and the stream starts again
  // from it: before and after a flash write.
  virtual bool canonicalizeForStorage() = 0;
  virtual esp_err_t restartAfterStorage(uint32_t& wait_ms) = 0;

 protected:
  // The panel's stream in pixel clocks, blanking included.
  struct Stream {
    uint32_t line_clocks = 0;
    uint32_t lines = 0;
    uint32_t pclk_hz = 0;
  };
  // Right behind its start in begin().
  void streamIs(const Stream& stream) {
    stream_ = stream;
    learnPlace();
  }
  void pixelClockIs(uint32_t pclk_hz) { stream_.pclk_hz = pclk_hz; }

  // From the interrupt at the end of every picture. True: a task woke up.
  __attribute__((always_inline)) inline bool frameEnded() {
    const uint32_t now_us = static_cast<uint32_t>(esp_timer_get_time());
    frames_ended_ = frames_ended_ + 1;
    watch_.frame(now_us);
    rgb_readout::noteFrameEnd(now_us);
    return rgb_page_slide::frame_done();
  }

  // Before a flash write takes the framebuffers.
  void stopStream() {
    endSlide(true);
    watch_.stop();
    stream_stopped_ = true;
  }

  // The stream started again, in step with the panel.
  void streamRestarted() {
    watch_.restart(stream_.line_clocks * stream_.lines, stream_.line_clocks * (stream_.lines - static_cast<uint32_t>(_fb_height)),
                   stream_.pclk_hz / 1000000U);
    ++since_right_.restarts;
    place_.forget_looks();
    stream_stopped_ = false;
  }

  // Once per loop pass.
  void serviceStream() {
    // Once the LVGL band has its memory (display_manager.cpp).
    if (!stream_known_ && panel_handle_ && stream_.pclk_hz) {
      stream_known_ = true;
      rgb_readout::setPanel({static_cast<int32_t>(stream_.lines), static_cast<int32_t>(stream_.lines) - _fb_height}, periodUs());
      static RgbSlidingDisplay* display = nullptr;
      display = this;
      display_slide::offer([] { return display->startSlides(); });
      // Settings are written while the pixel clock stands still. The DMA is a
      // few pixels ahead of the glass: a line later the last one is out.
      rgb_pause::Panel panel;
      panel.frames = &frames_ended_;
      panel.period_us = periodUs();
      panel.settle_us = stream_.line_clocks / (stream_.pclk_hz / 1000000U) + 20U;
      panel.direct = true;
      panel.ready = [] {
        if (display->storage_transition_) return false;
        // A list goes on where it stands: only its next picture waits.
        if (!display_slide::list()) display->endSlide(true);
        return true;
      };
      panel.stood = [](uint32_t us) {
        display->watch_.stood(us);
        rgb_readout::stood(us);
        ++display->since_right_.pauses;
      };
      panel.unsure = [] { return display->stream_stopped_ && !display->storage_transition_; };
      panel.revive = [] { return display->reviveStream(); };
      rgb_pause::offer(panel);
      offerFullFrames();
    }
    straightenPicture();
    checkPlace();
  }

  esp_lcd_panel_handle_t panel_handle_ = nullptr;
  uint16_t* framebuffers_[2] = {nullptr, nullptr};
  uint8_t active_index_ = 0;   // the one the panel shows
  uint8_t pending_index_ = 0;  // the one that is drawn out of sight
  bool atomic_pending_ = false;
  bool storage_transition_ = false;
  bool canonical_fb0_valid_ = true;

 private:
  // The camera's full screen has both framebuffers (rgb_full_frames.h).
  void offerFullFrames() {
    static RgbSlidingDisplay* display = nullptr;
    display = this;
    rgb_full_frames::Panel full;
    full.handle = panel_handle_;
    full.framebuffers[0] = framebuffers_[0];
    full.framebuffers[1] = framebuffers_[1];
    full.width = _fb_width;
    full.height = _fb_height;
    full.take = [] { return display->takeFramebuffers(); };
    full.shown = [] { return display->active_index_; };
    full.shows = [](uint8_t framebuffer) {
      display->active_index_ = framebuffer;
      display->canonical_fb0_valid_ = framebuffer == 0;
      display->_framebuffer = display->framebuffers_[framebuffer];
    };
    full.still = [] {
      return !display->sliding_ && !display->atomic_pending_ && !display->storage_transition_ && !display->stream_stopped_;
    };
    full.quarters = [] { return static_cast<uint8_t>(display->_rotation & 3U); };
    rgb_full_frames::offer(full);
  }

  // No page moves, no frame waits out of sight, and the DMA has left the lists
  // of the last page.
  bool takeFramebuffers() {
    if (storage_transition_) return false;
    endSlide(true);
    if (atomic_pending_) {
      // Armed, but nothing was drawn.
      atomic_pending_ = false;
      _framebuffer = framebuffers_[active_index_];
    }
    for (const uint32_t started = millis(); !rgb_page_slide::left() && millis() - started < 100U;) delay(1);
    return true;
  }

  // False leaves it to the library.
  bool pushChanged(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
    if ((_rotation & 1U) || !_framebuffer || x < 0 || y < 0 || x + w > _fb_width || y + h > _fb_height) return false;
    const bool turned = _rotation == 2;
    uint16_t* const top = _framebuffer + static_cast<size_t>(turned ? _fb_height - y - h : y) * _fb_width;
    if (turned) {
      turned_copy::copy_180(top + static_cast<size_t>(h) * _fb_width - 1 - x, _fb_width, data, w, h);
    } else {
      changed_copy::rows(top + x, _fb_width, data, w, h);
    }
    Cache_WriteBack_Addr(reinterpret_cast<uint32_t>(top), static_cast<uint32_t>(_fb_width * h * 2));
    return true;
  }

  uint32_t periodUs() const { return stream_.line_clocks * stream_.lines / (stream_.pclk_hz / 1000000U); }

  // The pages are to go with the finger. False: something has the framebuffers.
  bool startSlides() {
    if (atomic_pending_ || storage_transition_) return false;
    rgb_page_slide::Config slide;
    slide.framebuffers[0] = framebuffers_[0];
    slide.framebuffers[1] = framebuffers_[1];
    slide.width = _fb_width;
    slide.height = _fb_height;
    slide.period_us = periodUs();
    if (rgb_page_slide::init(slide, active_index_)) useSlides();
    return true;
  }

  // The panel gets no picture any more. The VSYNC interrupt stays off
  // afterwards, as at boot: it would start the stream from framebuffer 0 in
  // every blanking.
  bool reviveStream() {
    if (!panel_handle_ || storage_transition_) return false;
    endSlide(true);
    watch_.stop();
    const esp_err_t err = rgb_stream::start_anew(panel_handle_);
    PERIPH_RCC_ATOMIC() {
      lcd_ll_enable_interrupt(&LCD_CAM, LCD_LL_EVENT_RGB, false);
      lcd_ll_clear_interrupt_status(&LCD_CAM, LCD_LL_EVENT_RGB);
    }
    if (err != ESP_OK) return false;
    streamRestarted();
    return true;
  }

#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
  // While a page or a list moved: "0:94 12:96" is 94 bytes from the first
  // picture on and 96 from number 12 on.
  void logTrace() {
    const rgb_place::Trace& trace = rgb_page_slide::trace();
    char line[96];
    int at = 0;
    for (int i = 0; i < trace.changes && i < rgb_place::Trace::kPlaces && at < static_cast<int>(sizeof(line)); ++i) {
      at += snprintf(line + at, sizeof(line) - at, " %u:%u", trace.picture[i], trace.bytes[i]);
    }
    line[at < static_cast<int>(sizeof(line)) ? at : static_cast<int>(sizeof(line)) - 1] = 0;
    Serial.printf("[Display/S3] Bytes waiting while it moved, %u pictures:%s%s, right are %lu and %lu\n", trace.pictures, line,
                  trace.changes > rgb_place::Trace::kPlaces ? " ..." : "", static_cast<unsigned long>(place_.right(0)), static_cast<unsigned long>(place_.right(1)));
  }
#endif

  uint32_t blankUs() const {
    return stream_.line_clocks * (stream_.lines - static_cast<uint32_t>(_fb_height)) / (stream_.pclk_hz / 1000000U);
  }

  // The end of the picture that is sent now. False: none came.
  bool waitForPicture() const {
    const uint32_t before = frames_ended_;
    const uint32_t started_us = micros();
    while (frames_ended_ == before) {
      if (micros() - started_us > 3U * periodUs()) return false;
    }
    return true;
  }

  // Right behind the start, which begins with the first pixel, and with the
  // backlight still off: what waits for the panel when the picture is right,
  // for each framebuffer. Both are black.
  void learnPlace() {
    const int dma = rgb_pause::channel();
    uint32_t fifo[2] = {0, 0};
    bool looked = dma >= 0;
    for (uint8_t framebuffer = 0; looked && framebuffer < 2; ++framebuffer) {
      if (framebuffer && esp_lcd_panel_draw_bitmap(panel_handle_, 0, 0, _fb_width, _fb_height, framebuffers_[framebuffer]) != ESP_OK) break;
      // The one that is sent now, one the DMA may already have begun, and the
      // first of this framebuffer.
      looked = waitForPicture() && waitForPicture() && waitForPicture();
      for (int i = 0; looked && i < rgb_place::Check::kSame; ++i) {
        delayMicroseconds(rgb_place::kFromUs);
        fifo[framebuffer] = rgb_panel_dma::fifo_state(dma);
        place_.look(framebuffer, rgb_panel_dma::waiting(dma), millis());
      }
    }
    if (esp_lcd_panel_draw_bitmap(panel_handle_, 0, 0, _fb_width, _fb_height, framebuffers_[0]) != ESP_OK || !place_.known()) place_.switch_off();
    if (place_.on()) {
      Serial.printf("[Display/S3] Picture in its place: %lu and %lu bytes wait for the panel between two pictures (0x%lx 0x%lx)\n",
                    static_cast<unsigned long>(place_.right(0)), static_cast<unsigned long>(place_.right(1)),
                    static_cast<unsigned long>(fifo[0]), static_cast<unsigned long>(fifo[1]));
    } else {
      Serial.printf("[Display/S3] The picture's place cannot be told: %lu bytes at last\n", static_cast<unsigned long>(place_.last()));
    }
  }

  // Once per loop pass: a look when it falls between two pictures, a few times
  // a second. A picture beside its place starts anew right there, in the
  // blanking, and the log says what the stream went through since it was right.
  void checkPlace() {
    if (!place_.on() || atomic_pending_ || storage_transition_ || stream_stopped_ || sliding_ || rgb_pause::g_standing || !rgb_page_slide::left()) return;
    // Which framebuffer waits for the panel is not known then.
    if (rgb_full_frames::switching()) return;
    const uint32_t blank_us = blankUs();
    if (!rgb_place::looks_now(since_us(rgb_readout::g_frame_end_us), blank_us)) return;
    const int dma = rgb_pause::channel();
    if (dma < 0) return;
    const uint32_t bytes = rgb_panel_dma::waiting(dma);
    const uint32_t fifo = rgb_panel_dma::fifo_state(dma);
    // Held up on the way here: the panel may take pixels again.
    if (bytes != rgb_panel_dma::waiting(dma) || !rgb_place::looks_now(since_us(rgb_readout::g_frame_end_us), blank_us)) return;
    const char* said = nullptr;
    const uint8_t shown = active_index_;
    switch (place_.look(shown, bytes, millis())) {
      case rgb_place::Check::Found::Nothing: return;
      case rgb_place::Check::Found::Right: since_right_ = SinceRight(); return;
      case rgb_place::Check::Found::Moved: {
        const SinceRight since = since_right_;
        // Early in a blanking: the panel's own VSYNC is still to come.
        bool seen = false;
        rgb_pause::wait_for_frame(frames_ended_, seen);
        delayMicroseconds(rgb_place::kFromUs);
        const bool started = reviveStream();
        place_.started_anew(millis());
        char line[208];
        snprintf(line, sizeof(line), "Picture beside its place: %lu bytes wait for the panel, not %lu (framebuffer %u, 0x%lx); since it was right %u pauses of the pixel clock, %u restarts, %u pages, %u lists. Started anew: %s",
                 static_cast<unsigned long>(bytes), static_cast<unsigned long>(place_.right(shown)), shown, static_cast<unsigned long>(fifo), since.pauses, since.restarts, since.pages, since.lists, started ? "ok" : "failed");
        Serial.printf("[Display/S3] %s\n", line);
        // For a panel nobody listens to. Once per run is enough.
        if (!place_reported_) CrashLog::appendPanelStreamReport(line);
        place_reported_ = true;
        return;
      }
      case rgb_place::Check::Found::Back: said = "The picture is in its place again"; break;
      case rgb_place::Check::Found::NotCured: said = "The start anew changed nothing, no more of them"; break;
      case rgb_place::Check::Found::Unsteady: said = "What waits for the panel changes all the time, the picture's place cannot be told"; break;
    }
    since_right_ = SinceRight();
    Serial.printf("[Display/S3] %s: %lu bytes, right are %lu\n", said, static_cast<unsigned long>(bytes), static_cast<unsigned long>(place_.right(shown)));
  }

  // At most one restart in that time: a cure that does not help must not blink.
  static constexpr uint32_t kStraightenPauseMs = 10000;

  // The UI's connection (display_slide.h).
  void useSlides() {
    static RgbSlidingDisplay* display = nullptr;
    display = this;
    display_slide::use({[](PageWay) { return display->slideReady(); },
                        [](PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
                          return display->beginSlide(way, head, strip, background, edge);
                        },
                        rgb_page_slide::follow, rgb_page_slide::open, rgb_page_slide::settle, rgb_page_slide::settled,
                        [](bool forward) { display->endSlide(forward); }, [] { return display->sliding(); },
                        [](uint32_t& pictures, uint32_t& longest_us, uint32_t& late) {
                          const rgb_page_slide::Report report = rgb_page_slide::report();
                          pictures = report.pictures;
                          longest_us = report.longest_us;
                          late = report.late;
                        },
                        rgb_list_ring::service, nullptr, true});
  }

  // A picture that slipped (rgb_scanout_watch.h) stays shifted until the
  // stream starts again: the same one-shot restart as after a flash write and
  // after the update check. Never while a hidden frame is drawn.
  void straightenPicture() {
    if (atomic_pending_ || storage_transition_ || sliding_) return;
    const uint32_t now = millis();
    const int32_t slipped = watch_.slipped();
    if (slipped && (!straightened_ms_ || now - straightened_ms_ >= kStraightenPauseMs)) {
      straightened_ms_ = now | 1U;
      if (rgb_pause::just_ended()) {
        rgb_pause::give_up();
        Serial.println("[Display/S3] The picture slipped after a pause of the pixel clock: settings are written behind a dark screen until the restart");
      }
      // A picture that slips with the sliding page twice is worse than none.
      if (slide_ended_ms_ && now - slide_ended_ms_ < 2000U && ++slide_slips_ >= 2 && !slide_off_) {
        slide_off_ = true;
        Serial.println("[Slide/S3] Off until the restart: the picture slipped twice");
      }
      uint32_t wait_ms = 0;
      const bool copied = canonicalizeForStorage();
      if (!copied) storage_transition_ = false;
      const esp_err_t err = copied ? restartAfterStorage(wait_ms) : ESP_ERR_INVALID_STATE;
      Serial.printf("[Display/S3] Picture had slipped: frames ended %ld pixel clocks late, stream restarted (%s) in %lu ms\n",
                    static_cast<long>(slipped), esp_err_to_name(err), static_cast<unsigned long>(wait_ms));
    }
#if defined(HOMETILES_TEST_BUILD) || defined(HOMETILES_TEST_BETA)
    if (now - watch_logged_ms_ >= 60000U) {
      watch_logged_ms_ = now;
      Serial.printf("[Display/S3] Picture in step, frame ends within %ld pixel clocks, %lu frames so far, %lu bytes wait in framebuffer %u, right are %lu%s\n",
                    static_cast<long>(watch_.take_spread()), static_cast<unsigned long>(frames_ended_), static_cast<unsigned long>(place_.last()),
                    active_index_, static_cast<unsigned long>(place_.right(active_index_)), place_.on() ? "" : " (off)");
    }
#endif
  }

  Stream stream_;
  volatile uint32_t frames_ended_ = 0;
  rgb_scanout::Watch watch_;
  // What the stream went through since the picture was last seen in its place.
  struct SinceRight {
    uint16_t pauses = 0;
    uint16_t restarts = 0;
    uint16_t pages = 0;
    uint16_t lists = 0;
  };
  rgb_place::Check place_;
  SinceRight since_right_;
  bool place_reported_ = false;
  uint32_t straightened_ms_ = 0;
  bool sliding_ = false;
  bool stream_known_ = false;
  bool stream_stopped_ = false;  // for a flash write, and not seen starting again
  bool slide_off_ = false;
  uint8_t slide_slips_ = 0;
  uint32_t slide_ended_ms_ = 0;
  uint32_t watch_logged_ms_ = 0;
};

#endif  // DEVICE_ESP32_S3_RGB_480

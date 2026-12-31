#include "src/devices/waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.h"
#include "src/devices/device_select.h"
#include "src/devices/common/changed_copy.h"
#include "src/devices/common/rgb_bounce_slide.h"
#include "src/devices/common/rgb_full_frames.h"
#include "src/devices/common/rgb_pause.h"
#include "src/devices/common/rgb_readout.h"
#include "src/devices/common/rgb_stream_start.h"
#include "src/devices/common/touch_direct_log.h"
#include "src/devices/common/turned_copy.h"

// Every .cpp of the sketch compiles for every profile: the ESP32-S3-only
// headers below (Arduino_GFX_Library, esp_phy_init.h) exist only in this
// board's build, as in the other S3 profiles.
#if defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B)

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <LittleFS.h>
#include "waveshare_lcd_port.h"

#include <SD.h>
#include <SPI.h>

#include <WiFi.h>
#include <Wire.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_phy_init.h>
#include <esp_timer.h>
#include <esp_private/periph_ctrl.h>
#include <hal/lcd_ll.h>

#include <algorithm>
#include <cstring>
#include <vector>

// Temporary bring-up diagnostics. Build with
//   --extra-define HOMETILES_S3_LCD7_TOUCH_DIAG
// to mirror touch and RGB-resync state to UART0 (the CH343 port), because the
// normal Serial console is the native USB CDC port on this board.
#if defined(HOMETILES_S3_LCD7_TOUCH_DIAG)
#define HT7_DIAG(...) do { Serial0.printf(__VA_ARGS__); } while (0)
#else
#define HT7_DIAG(...) do { } while (0)
#endif

// Test builds report how late the bounce buffers are refilled
// (logRefillTiming). Releases do not measure anything.
#if defined(HOMETILES_TEST_BUILD) || defined(HOMETILES_TEST_BETA)
#define HT7_REFILL_TIMING 1
#else
#define HT7_REFILL_TIMING 0
#endif

namespace DeviceWaveshareS3TouchLCD7B {

    static uint8_t g_brightness = 255;
    static bool g_littlefs_ready = false;

    // Software rotation. The RGB panel has no hardware rotation: the flush
    // is transposed into the panel's fixed 1024x600 scan order. An upright
    // layout is 600x1024; 90/270 turn it into the panel, 180 flips the
    // landscape UI. The touch mapping uses the same effective rotation.
    static uint8_t g_rotation = 0;
    static bool g_upright = false;
    static uint16_t* g_rotate_buffer = nullptr;
    static size_t g_rotate_buffer_pixels = 0;
    static constexpr size_t kRotateScratchPixels = 600U * 200U;
    static uint16_t g_rotate_line[1024];

    // Touch: GT911 on the CH32V003's I2C0 bus (SDA 8, SCL 9), address 0x5D,
    // its coordinates 1:1 on the native 1024x600 panel.
    static constexpr int8_t kTouchSda = 8;
    static constexpr int8_t kTouchScl = 9;
    static constexpr uint32_t kTouchFrequency = 400000;
    static constexpr uint8_t kTouchAddressPrimary = 0x5D;
    static constexpr uint8_t kTouchAddressAlternate = 0x14;
    static constexpr uint16_t kTouchProductIdRegister = 0x8140;
    static constexpr uint16_t kTouchStatusRegister = 0x814E;
    static constexpr uint16_t kTouchPointRegister = 0x814F;
    // The GT911 reset line is not a GPIO on this board. It is EXIO1 of the
    // CH32V003 helper MCU, and the I2C address is latched on the rising edge of
    // that reset from the INT line (low -> 0x5D, high -> 0x14). The vendor
    // board configuration drives INT low during the reset pulse.
    static constexpr int8_t kTouchIntPin = 4;

    // microSD by SPI, its chip select is EXIO4 below.
    static constexpr int8_t kSdSck = 12;
    static constexpr int8_t kSdMiso = 13;
    static constexpr int8_t kSdMosi = 11;
    static constexpr int8_t kSdUnusedCs = 15;
    static constexpr uint32_t kSdFrequency = 4000000;

    // The CH32V003 helper MCU: outputs and backlight.
    static constexpr uint8_t kCh32Address = 0x24;
    static constexpr uint8_t kCh32RegDirection = 0x02;
    static constexpr uint8_t kCh32RegOutput = 0x03;
    static constexpr uint8_t kCh32RegPwm = 0x05;

    static constexpr uint8_t kCh32PinTouchReset = 1 << 1;  // EXIO1
    static constexpr uint8_t kCh32PinBacklightEn = 1 << 2; // EXIO2, the backlight's power
    static constexpr uint8_t kCh32PinLcdReset   = 1 << 3;  // EXIO3
    static constexpr uint8_t kCh32PinSdCs       = 1 << 4;  // EXIO4
    // Bit 5 (EXIO5, USB_SEL) stays 0: with 1 the USB port's lines go to CAN.
    static constexpr uint8_t kCh32PinLcdVddEn   = 1 << 6;  // EXIO6
    static constexpr uint8_t kCh32OutputsIdle =
        kCh32PinTouchReset | kCh32PinBacklightEn | kCh32PinLcdReset |
        kCh32PinSdCs | kCh32PinLcdVddEn;  // 0x5E

    // Keep a held point across normal GT911 "no new frame" polls, but do not
    // let a broken I2C/data path leave LVGL pressed forever. At the 8 ms input
    // period, 16 consecutive real errors give the bus roughly 128 ms to recover.
    static constexpr uint8_t kTouchErrorReleaseThreshold = 16;

    // The GT911 reset sequence drives the CH32V003 outputs (TP_RST, LCD_BL,
    // LCD_RST) and retries on every poll while no GT911 answers, which blocks
    // the loop for roughly 300 ms each time; the error-release threshold below
    // bounds a stuck press.
    static constexpr bool kTouchEnabled = true;
    static bool g_touch_ready = false;
    static uint8_t g_touch_address = 0;
    static bool g_touch_active = false;
    static int16_t g_touch_last_x = 0;
    static int16_t g_touch_last_y = 0;
    static uint8_t g_touch_status_error_streak = 0;
    static uint8_t g_touch_point_error_streak = 0;

    // One frame of this panel: 1194 x 634 clocks at 21 MHz.
    static constexpr uint32_t kLineClocks =
        EXAMPLE_LCD_WIDTH + EXAMPLE_LCD_RGB_TIMING_HPW +
        EXAMPLE_LCD_RGB_TIMING_HBP + EXAMPLE_LCD_RGB_TIMING_HFP;
    static constexpr uint32_t kFrameLines =
        EXAMPLE_LCD_HEIGHT + EXAMPLE_LCD_RGB_TIMING_VPW +
        EXAMPLE_LCD_RGB_TIMING_VBP + EXAMPLE_LCD_RGB_TIMING_VFP;
    static constexpr uint32_t kRgbFramePeriodMs =
        (kLineClocks * kFrameLines * 1000U + EXAMPLE_LCD_RGB_TIMING_FREQ_HZ - 1U) /
        EXAMPLE_LCD_RGB_TIMING_FREQ_HZ;

#if HT7_REFILL_TIMING
    // The panel's own clock in nanoseconds, for the refill timing below.
    static constexpr int64_t kLineNs =
        (EXAMPLE_LCD_WIDTH + EXAMPLE_LCD_RGB_TIMING_HPW +
         EXAMPLE_LCD_RGB_TIMING_HBP + EXAMPLE_LCD_RGB_TIMING_HFP) *
        1000000000LL / EXAMPLE_LCD_RGB_TIMING_FREQ_HZ;
    static constexpr int64_t kFrameNs =
        (EXAMPLE_LCD_WIDTH + EXAMPLE_LCD_RGB_TIMING_HPW +
         EXAMPLE_LCD_RGB_TIMING_HBP + EXAMPLE_LCD_RGB_TIMING_HFP) *
        (EXAMPLE_LCD_HEIGHT + EXAMPLE_LCD_RGB_TIMING_VPW +
         EXAMPLE_LCD_RGB_TIMING_VBP + EXAMPLE_LCD_RGB_TIMING_VFP) *
        1000000000LL / EXAMPLE_LCD_RGB_TIMING_FREQ_HZ;
    static constexpr int32_t kBounceLines =
        EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE / EXAMPLE_LCD_WIDTH;
    // A refill has the time the panel needs for the other bounce buffer.
    static constexpr int32_t kRefillBudgetNs =
        static_cast<int32_t>(kLineNs * kBounceLines);
    // The driver reports a frame after the refill with its last lines, which
    // starts when the panel still has two buffers of lines to show. The VSYNC
    // interrupt is taken to come at the end of the pulse; should it come at
    // its start, the refill times read 4 lines (0.23 ms) too long and the
    // count of slow frames is an upper bound. The interrupt's delay is exact.
    static constexpr int64_t kLastRefillDueNs =
        kLineNs * (EXAMPLE_LCD_RGB_TIMING_VBP + EXAMPLE_LCD_HEIGHT -
                   2 * kBounceLines);

    // Written by the panel's interrupts, once per frame each, and printed by
    // the loop. Statics in internal RAM: the display object lies in PSRAM.
    struct RefillTiming {
        int64_t vsync_due_ns = 0;        // this frame's VSYNC, on time
        int32_t vsync_late_ns = 0;       // the worst interrupt behind it
        int32_t fastest_ns = INT32_MAX;  // last refill of a frame, done
        int32_t slowest_ns = 0;
        uint32_t frames = 0;
        uint32_t slow = 0;               // longer than kRefillBudgetNs
    };
    static RefillTiming g_refill;
    static portMUX_TYPE g_refill_mux = portMUX_INITIALIZER_UNLOCKED;
    static uint32_t g_refill_logged_ms = 0;

    // The panel's clock is exact, so the earliest VSYNC interrupt is taken as
    // the one on time and the others are measured against it. 10 ns more than
    // a frame per frame: the reference follows the earliest interrupts and
    // does not run ahead of them over hours.
    static inline __attribute__((always_inline)) void noteVsync(
        int64_t now_ns, bool count)
    {
        g_refill.vsync_due_ns += kFrameNs + 10;
        const int64_t late_ns = now_ns - g_refill.vsync_due_ns;
        if (late_ns < 0 || late_ns > kFrameNs / 2) {
            g_refill.vsync_due_ns = now_ns;
            return;
        }
        if (count && late_ns > g_refill.vsync_late_ns) {
            g_refill.vsync_late_ns = static_cast<int32_t>(late_ns);
        }
    }

    static inline __attribute__((always_inline)) void noteRefill(
        int64_t now_ns, bool count)
    {
        const int64_t took_ns =
            now_ns - g_refill.vsync_due_ns - kLastRefillDueNs;
        if (!count || took_ns < 0 || took_ns > kFrameNs / 2) {
            return;
        }
        const int32_t took = static_cast<int32_t>(took_ns);
        ++g_refill.frames;
        if (took > kRefillBudgetNs) ++g_refill.slow;
        if (took < g_refill.fastest_ns) g_refill.fastest_ns = took;
        if (took > g_refill.slowest_ns) g_refill.slowest_ns = took;
    }

    // One line every 10 s while refills run out of time, else one a minute.
    static void logRefillTiming()
    {
        const uint32_t now_ms = millis();
        const uint32_t since_ms = now_ms - g_refill_logged_ms;
        // Most passes of the loop end here, without holding the interrupts.
        if (since_ms < 10000U || (since_ms < 60000U && g_refill.slow == 0)) {
            return;
        }
        portENTER_CRITICAL(&g_refill_mux);
        const RefillTiming seen = g_refill;
        const bool print = seen.slow > 0 || since_ms >= 60000U;
        if (print) {
            g_refill = RefillTiming();
            g_refill.vsync_due_ns = seen.vsync_due_ns;
        }
        portEXIT_CRITICAL(&g_refill_mux);
        if (!print) {
            return;
        }
        g_refill_logged_ms = now_ms;
        if (seen.frames == 0) {
            return;
        }
        Serial.printf(
            "[Display/S3] Refill took %ld-%ld us of %ld us, interrupt up to "
            "%ld us late, %lu of %lu frames too slow\n",
            static_cast<long>(seen.fastest_ns / 1000),
            static_cast<long>(seen.slowest_ns / 1000),
            static_cast<long>(kRefillBudgetNs / 1000),
            static_cast<long>(seen.vsync_late_ns / 1000),
            static_cast<unsigned long>(seen.slow),
            static_cast<unsigned long>(seen.frames));
    }
#endif

    // The display lifecycle of the proven ESP32-S3 RGB profiles (Guition
    // ESP32-4848S040, Waveshare S3 4/4B), with this panel's pin map,
    // timings and bounce buffer: two framebuffers in PSRAM, normal updates
    // drawn into the visible one, a full-screen change drawn into the hidden
    // one and switched at the frame boundary (atomic frame), and one explicit
    // driver restart after every flash write. Unlike those profiles the VSYNC
    // interrupt stays enabled, because this panel runs with a bounce buffer. The RGB peripheral is driven directly: ESP32_Display_Panel
    // depends on ESP32_IO_Expander, whose port sources install the legacy
    // I2C driver and abort at boot because the touch bus uses the new one.
    // Internal linkage, as in the reference profile: the class's IRAM
    // callbacks defined in its body would otherwise be inline functions with
    // external linkage in COMDAT sections, where the Xtensa linker cannot
    // place their literals ("dangerous relocation: l32r").
    static void useSlides();
    static void offerSlides();
    static uint8_t effectiveRotation();

    namespace {
    class WaveshareS3Lcd7AtomicDisplay final : public Arduino_RGB_Display {
     public:
      WaveshareS3Lcd7AtomicDisplay(uint8_t rotation, Arduino_DataBus* bus)
          : Arduino_RGB_Display(
                EXAMPLE_LCD_WIDTH, EXAMPLE_LCD_HEIGHT, nullptr, rotation, true,
                bus, GFX_NOT_DEFINED, nullptr, 0) {}

      bool begin(int32_t speed = GFX_NOT_DEFINED) override {
        if (speed != GFX_SKIP_DATABUS_BEGIN && _bus && !_bus->begin()) {
          return false;
        }

        if (_rst != GFX_NOT_DEFINED) {
          pinMode(_rst, OUTPUT);
          digitalWrite(_rst, HIGH);
          delay(100);
          digitalWrite(_rst, LOW);
          delay(120);
          digitalWrite(_rst, HIGH);
          delay(120);
        } else if (_bus) {
          _bus->sendCommand(0x01);
          delay(120);
        }

        if (_bus && _init_operations_len > 0) {
          _bus->batchOperation(
              const_cast<uint8_t*>(_init_operations), _init_operations_len);
        }
        esp_lcd_rgb_panel_config_t config{};
        config.clk_src = LCD_CLK_SRC_DEFAULT;
        config.timings.pclk_hz = EXAMPLE_LCD_RGB_TIMING_FREQ_HZ;
        config.timings.h_res = EXAMPLE_LCD_WIDTH;
        config.timings.v_res = EXAMPLE_LCD_HEIGHT;
        config.timings.hsync_pulse_width = EXAMPLE_LCD_RGB_TIMING_HPW;
        config.timings.hsync_back_porch = EXAMPLE_LCD_RGB_TIMING_HBP;
        config.timings.hsync_front_porch = EXAMPLE_LCD_RGB_TIMING_HFP;
        config.timings.vsync_pulse_width = EXAMPLE_LCD_RGB_TIMING_VPW;
        config.timings.vsync_back_porch = EXAMPLE_LCD_RGB_TIMING_VBP;
        config.timings.vsync_front_porch = EXAMPLE_LCD_RGB_TIMING_VFP;
        config.timings.flags.hsync_idle_low = 0;
        config.timings.flags.vsync_idle_low = 0;
        config.timings.flags.de_idle_high = 0;
        // The panel latches data on the rising PCLK edge, so the peripheral
        // must launch it on the falling edge.
        config.timings.flags.pclk_active_neg = 1;
        config.timings.flags.pclk_idle_high = 0;
        config.data_width = 16;
        // ESP-IDF 6 names the frame buffer and panel formats instead of a
        // bit count: RGB565 in the buffer, RGB565 on the 16 data lines.
        config.in_color_format = LCD_COLOR_FMT_RGB565;
        config.out_color_format = LCD_COLOR_FMT_RGB565;
        config.num_fbs = 2;
        config.bounce_buffer_size_px = EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE;
        config.dma_burst_size = 64;
        config.hsync_gpio_num = static_cast<gpio_num_t>(EXAMPLE_LCD_RGB_IO_HSYNC);
        config.vsync_gpio_num = static_cast<gpio_num_t>(EXAMPLE_LCD_RGB_IO_VSYNC);
        config.de_gpio_num = static_cast<gpio_num_t>(EXAMPLE_LCD_RGB_IO_DE);
        config.pclk_gpio_num = static_cast<gpio_num_t>(EXAMPLE_LCD_RGB_IO_PCLK);
        config.disp_gpio_num = static_cast<gpio_num_t>(EXAMPLE_LCD_RGB_IO_DISP);
        const int data_pins[16] = {
            EXAMPLE_LCD_RGB_IO_DATA0,
            EXAMPLE_LCD_RGB_IO_DATA1,
            EXAMPLE_LCD_RGB_IO_DATA2,
            EXAMPLE_LCD_RGB_IO_DATA3,
            EXAMPLE_LCD_RGB_IO_DATA4,
            EXAMPLE_LCD_RGB_IO_DATA5,
            EXAMPLE_LCD_RGB_IO_DATA6,
            EXAMPLE_LCD_RGB_IO_DATA7,
            EXAMPLE_LCD_RGB_IO_DATA8,
            EXAMPLE_LCD_RGB_IO_DATA9,
            EXAMPLE_LCD_RGB_IO_DATA10,
            EXAMPLE_LCD_RGB_IO_DATA11,
            EXAMPLE_LCD_RGB_IO_DATA12,
            EXAMPLE_LCD_RGB_IO_DATA13,
            EXAMPLE_LCD_RGB_IO_DATA14,
            EXAMPLE_LCD_RGB_IO_DATA15,
        };
        for (size_t i = 0; i < 16; ++i) {
            config.data_gpio_nums[i] = static_cast<gpio_num_t>(data_pins[i]);
        }
        config.flags.disp_active_low = false;
        config.flags.refresh_on_demand = false;
        config.flags.fb_in_psram = true;
        config.flags.double_fb = true;
        config.flags.no_fb = false;
        config.flags.bb_invalidate_cache = false;

        esp_err_t err = esp_lcd_new_rgb_panel(&config, &panel_handle_);
        if (err == ESP_OK) {
          esp_lcd_rgb_panel_event_callbacks_t callbacks{};
          callbacks.on_vsync = onVsync;
          callbacks.on_frame_buf_complete = onFrameComplete;
          callbacks.on_bounce_empty = onBounceEmpty;
          err = esp_lcd_rgb_panel_register_event_callbacks(
              panel_handle_, &callbacks, this);
        }
        if (err == ESP_OK) err = esp_lcd_panel_reset(panel_handle_);
        // panel_init() starts the stream and enables the VSYNC interrupt, and
        // on this board it stays enabled. With a bounce buffer the driver
        // keeps its place in the frame in software (bounce_pos_px,
        // bb_eof_count), advanced only by the GDMA EOF interrupt. One EOF that
        // is lost or late, as during a flash write, leaves the picture offset
        // and wrapped, and the only code that puts it back is the driver's
        // restart in the VSYNC interrupt. The reference profiles mask that
        // interrupt because they scan the framebuffer directly and have no
        // such state.
        if (err == ESP_OK) err = esp_lcd_panel_init(panel_handle_);
        if (err == ESP_OK) {
          err = esp_lcd_rgb_panel_get_frame_buffer(
              panel_handle_, 2, reinterpret_cast<void**>(&framebuffers_[0]),
              reinterpret_cast<void**>(&framebuffers_[1]));
        }
        if (err != ESP_OK || !framebuffers_[0] || !framebuffers_[1]) {
          Serial.printf(
              "[Display/S3] Double framebuffer init failed: %s (0x%X)\n",
              esp_err_to_name(err), static_cast<unsigned>(err));
          return false;
        }

        active_index_ = 0;
        pending_index_ = 0;
        atomic_pending_ = false;
        canonical_fb0_valid_ = true;
        _framebuffer = framebuffers_[0];
        // The graph's cursor under a finger goes in whole, between two passes
        // of the read-out (displayPushPixels, rgb_readout.h).
        rgb_readout::setPanel(
            rgb_readout::bounce_lines(kFrameLines, EXAMPLE_LCD_HEIGHT,
                                      EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE / EXAMPLE_LCD_WIDTH),
            kLineClocks * kFrameLines / (EXAMPLE_LCD_RGB_TIMING_FREQ_HZ / 1000000U));

        // The stock SDK sets CONFIG_LCD_RGB_RESTART_IN_VSYNC, so the driver
        // restarts the stream in every vertical blank. With a bounce buffer
        // its restart link starts at bounce buffer 0, not at framebuffer 0,
        // and the framebuffer switch is taken over when the bounce position
        // wraps, so double buffering keeps working.
        return true;
      }

      bool beginAtomicFrame(const char* reason) {
        if (!panel_handle_ || !framebuffers_[0] || !framebuffers_[1]) {
          return false;
        }
        if (storage_transition_ || rgb_full_frames::active()) return false;
        if (atomic_pending_) return true;
        endSlide(true);

        pending_index_ = active_index_ ^ 1U;
        if (pending_index_ == 0) canonical_fb0_valid_ = false;
        _framebuffer = framebuffers_[pending_index_];
        atomic_pending_ = true;
        atomic_started_ms_ = millis();
        atomic_reason_ = reason ? reason : "unknown";
        return true;
      }

      bool commitAtomicFrame() {
        if (!atomic_pending_ || !panel_handle_) return false;

        flush(true);
        if (pending_index_ == 0) canonical_fb0_valid_ = true;
        const uint32_t eof_start = frame_complete_count_;
        const esp_err_t err = esp_lcd_panel_draw_bitmap(
            panel_handle_, 0, 0, _fb_width, _fb_height,
            framebuffers_[pending_index_]);
        const bool presented =
            err == ESP_OK && waitForFrameCompletions(eof_start, 3,
                                                     kRgbFramePeriodMs * 5U + 20U);
        if (err == ESP_OK) {
          // Three EOFs cover the current frame, the one additional old frame that
          // IDF says DMA prefetch may emit, and the completed new frame.
          active_index_ = pending_index_;
          canonical_fb0_valid_ = active_index_ == 0;
        }
        _framebuffer = framebuffers_[active_index_];
        atomic_pending_ = false;
        atomic_reason_ = "none";
        atomic_started_ms_ = 0;
        return err == ESP_OK && presented;
      }

      void service() {
        serviceStream();
        // A software JPEG decode on this S3 can legitimately take several
        // seconds before LVGL reaches the first full-screen flush. Keep a generous
        // failsafe for truly abandoned transitions without cancelling valid work.
        if (!atomic_pending_ || atomic_started_ms_ == 0 ||
            millis() - atomic_started_ms_ < 15000U) {
          return;
        }
        _framebuffer = framebuffers_[active_index_];
        atomic_pending_ = false;
        atomic_started_ms_ = 0;
        Serial.printf(
            "[Display/S3] Atomic redraw timeout, keeping framebuffer %u\n",
            static_cast<unsigned>(active_index_));
        atomic_reason_ = "none";
      }

      bool canonicalizeForStorage() {
        if (!panel_handle_) return false;
        stopStream();
        storage_transition_ = true;
        if (atomic_pending_) {
          commitAtomicFrame();
        }
        if (active_index_ == 0) {
          _framebuffer = framebuffers_[0];
          canonical_fb0_valid_ = true;
          return true;
        }

        memcpy(framebuffers_[0], framebuffers_[active_index_], _framebuffer_size);
        // The CPU copy lands in cached PSRAM. Write the complete canonical frame
        // back before RGB GDMA is allowed to scan framebuffer 0.
        Cache_WriteBack_Addr(
            reinterpret_cast<uint32_t>(framebuffers_[0]), _framebuffer_size);
        canonical_fb0_valid_ = true;
        const uint32_t eof_start = frame_complete_count_;
        const esp_err_t err = esp_lcd_panel_draw_bitmap(
            panel_handle_, 0, 0, _fb_width, _fb_height, framebuffers_[0]);
        if (err == ESP_OK) {
          waitForFrameCompletions(eof_start, 3, kRgbFramePeriodMs * 5U + 20U);
        }
        if (err == ESP_OK) {
          active_index_ = 0;
        }
        _framebuffer = framebuffers_[active_index_];
        // Even if draw_bitmap or the diagnostic EOF wait fails, framebuffer 0 is
        // a complete cache-flushed copy. The storage-end one-shot restart is
        // hardwired by IDF to this canonical buffer and can still recover it.
        return canonical_fb0_valid_;
      }

      esp_err_t restartAfterStorage(uint32_t& wait_ms) {
        wait_ms = 0;
        if (!panel_handle_ || !canonical_fb0_valid_) {
          storage_transition_ = false;
          return ESP_ERR_INVALID_STATE;
        }

        restart_vsync_seen_ = false;
        restart_one_shot_armed_ = true;
        const uint32_t started_ms = millis();
        esp_err_t err = esp_lcd_rgb_panel_restart(panel_handle_);
        if (err == ESP_OK) {
          while (!restart_vsync_seen_ &&
                 millis() - started_ms < kRgbFramePeriodMs * 3U + 20U) {
            delay(1);
          }
          if (!restart_vsync_seen_) {
            err = ESP_ERR_TIMEOUT;
          } else {
            const uint32_t eof_start = restart_eof_baseline_;
            if (!waitForFrameCompletions(eof_start, 2,
                                         kRgbFramePeriodMs * 4U + 20U)) {
              err = ESP_ERR_TIMEOUT;
            }
          }
        }
        restart_one_shot_armed_ = false;
        if (restart_vsync_seen_) {
          // canonicalizeForStorage() made framebuffer 0 the visible one before
          // the write, and the restart in this vertical blank has put the
          // bounce position back.
          active_index_ = 0;
          _framebuffer = framebuffers_[0];
        }
        wait_ms = millis() - started_ms;
        storage_transition_ = false;
        return err;
      }

      // The page that follows the finger (rgb_bounce_slide.h): the UI draws the
      // new one into the other framebuffer while the panel gets rows of both.
      // Before anything else takes the framebuffers the slide ends.
      bool slideReady() const {
        return panel_handle_ && !atomic_pending_ && !storage_transition_ && !sliding_ && !rgb_full_frames::active() &&
               rgb_bounce_slide::ready();
      }

      bool beginSlide(rgb_bounce_slide::Start start) {
        if (!slideReady()) return false;
        start.from = active_index_;
        if (!rgb_bounce_slide::begin(start)) return false;
        sliding_ = true;
        // Without a page that comes the UI goes on in the one on show.
        if (display_slide::only_pulled()) return true;
        pending_index_ = active_index_ ^ 1U;
        if (pending_index_ == 0) canonical_fb0_valid_ = false;
        _framebuffer = framebuffers_[pending_index_];
        return true;
      }

      // forward: the page that came in stays. Otherwise the panel shows the old
      // framebuffer again and the UI draws into that one, the same page anew.
      void endSlide(bool forward) {
        if (!sliding_) return;
        sliding_ = false;
        if (forward && !display_slide::only_pulled()) active_index_ = pending_index_;
        rgb_bounce_slide::end(active_index_);
        canonical_fb0_valid_ = active_index_ == 0;
        _framebuffer = framebuffers_[active_index_];
      }

      bool sliding() const { return sliding_; }

      // Copies a row-major block in panel coordinates (end exclusive) into the
      // framebuffer LVGL currently draws to: the visible one, or the hidden one
      // while an atomic frame is open. The software rotation paths call it with
      // transposed data. The CPU copy lands in cached PSRAM and is written back
      // before RGB GDMA scans it.
      void writeRect(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                     const uint16_t* data) {
        if (!_framebuffer || !data || x0 < 0 || y0 < 0 || x1 > _fb_width ||
            y1 > _fb_height || x1 <= x0 || y1 <= y0) {
          return;
        }
        changed_copy::rows(_framebuffer + static_cast<size_t>(y0) * _fb_width + x0,
                           _fb_width, data, x1 - x0, y1 - y0);
        Cache_WriteBack_Addr(
            reinterpret_cast<uint32_t>(
                _framebuffer + static_cast<size_t>(y0) * _fb_width),
            static_cast<size_t>(y1 - y0) * _fb_width * sizeof(uint16_t));
      }

      // The same for a panel mounted upside down: the block's last pixel comes
      // first (turned_copy.h). Coordinates are the turned block's.
      void writeTurned(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                       const uint16_t* data) {
        if (!_framebuffer || !data || x0 < 0 || y0 < 0 || x1 > _fb_width ||
            y1 > _fb_height || x1 <= x0 || y1 <= y0) {
          return;
        }
        turned_copy::copy_180(
            _framebuffer + static_cast<size_t>(y1 - 1) * _fb_width + x1 - 1,
            _fb_width, data, x1 - x0, y1 - y0);
        Cache_WriteBack_Addr(
            reinterpret_cast<uint32_t>(
                _framebuffer + static_cast<size_t>(y0) * _fb_width),
            static_cast<size_t>(y1 - y0) * _fb_width * sizeof(uint16_t));
      }

      uint16_t* framebuffer(uint8_t index) const {
        return index < 2 ? framebuffers_[index] : nullptr;
      }

     private:
      void stopStream() { endSlide(true); }

      void serviceStream() {
        // Once the LVGL band has its memory (display_manager.cpp).
        if (slide_offered_ || !panel_handle_) return;
        slide_offered_ = true;
        offerSlides();
        // Settings are written while the pixel clock stands still. A frame's
        // end is told when its last rows go into a bounce buffer: two buffers
        // later the glass has them.
        constexpr uint32_t kMhz = EXAMPLE_LCD_RGB_TIMING_FREQ_HZ / 1000000U;
        constexpr uint32_t kRows = EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE / EXAMPLE_LCD_WIDTH;
        static WaveshareS3Lcd7AtomicDisplay* display = nullptr;
        display = this;
        rgb_pause::Panel panel;
        panel.frames = &frame_complete_count_;
        panel.period_us = kLineClocks * kFrameLines / kMhz;
        panel.settle_us = (2U * kRows + 2U) * kLineClocks / kMhz;
        panel.ready = [] {
          if (display->storage_transition_) return false;
          display->endSlide(true);
          return true;
        };
        panel.stood = rgb_readout::stood;
        // Behind bounce buffers the VSYNC interrupt stays on, as at boot.
        panel.revive = [] {
          if (display->storage_transition_) return false;
          display->endSlide(true);
          return rgb_stream::start_anew(display->panel_handle_) == ESP_OK;
        };
        rgb_pause::offer(panel);
        // The camera's full screen has both framebuffers (rgb_full_frames.h).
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
        full.still = [] { return !display->sliding_ && !display->atomic_pending_ && !display->storage_transition_; };
        full.quarters = [] { return effectiveRotation(); };
        rgb_full_frames::offer(full);
      }

      // No page moves and no frame waits out of sight.
      bool takeFramebuffers() {
        if (storage_transition_) return false;
        endSlide(true);
        if (atomic_pending_) {
          // Armed, but nothing was drawn.
          atomic_pending_ = false;
          atomic_started_ms_ = 0;
          _framebuffer = framebuffers_[active_index_];
        }
        return true;
      }

     public:
      // The pages are to go with the finger. False: something has the
      // framebuffers.
      bool startSlides() {
        if (atomic_pending_ || storage_transition_) return false;
        rgb_bounce_slide::Config slide;
        slide.panel = panel_handle_;
        slide.framebuffers[0] = framebuffers_[0];
        slide.framebuffers[1] = framebuffers_[1];
        slide.width = _fb_width;
        slide.height = _fb_height;
        slide.bounce_bytes = EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE * sizeof(uint16_t);
        slide.burst_bytes = 64;
        if (rgb_bounce_slide::init(slide)) useSlides();
        return true;
      }

     private:

      static bool IRAM_ATTR onBounceEmpty(esp_lcd_panel_handle_t, void* buffer, int first_pixel, int bytes, void*) {
        return rgb_bounce_slide::fill(buffer, first_pixel, bytes);
      }

      static bool IRAM_ATTR onFrameComplete(
          esp_lcd_panel_handle_t panel,
          const esp_lcd_rgb_panel_event_data_t* event_data, void* user_ctx) {
        (void)panel;
        (void)event_data;
        auto* self = static_cast<WaveshareS3Lcd7AtomicDisplay*>(user_ctx);
        if (self) ++self->frame_complete_count_;
#if HT7_REFILL_TIMING
        // A flash write holds the interrupts off behind a dark backlight.
        if (self) {
          noteRefill(esp_timer_get_time() * 1000, !self->storage_transition_);
        }
#endif
        rgb_readout::noteFrameEnd(static_cast<uint32_t>(esp_timer_get_time()));
        return rgb_bounce_slide::frame_done();
      }

      static bool IRAM_ATTR onVsync(
          esp_lcd_panel_handle_t panel,
          const esp_lcd_rgb_panel_event_data_t* event_data, void* user_ctx) {
        (void)panel;
        (void)event_data;
        auto* self = static_cast<WaveshareS3Lcd7AtomicDisplay*>(user_ctx);
#if HT7_REFILL_TIMING
        if (self) {
          noteVsync(esp_timer_get_time() * 1000, !self->storage_transition_);
        }
#endif
        if (!self || !self->restart_one_shot_armed_) return false;

        // The IDF ISR calls this callback before its restart routine, so the
        // restart of this vertical blank follows. The interrupt stays enabled.
        self->restart_one_shot_armed_ = false;
        self->restart_eof_baseline_ = self->frame_complete_count_;
        self->restart_vsync_seen_ = true;
        return false;
      }

      bool waitForFrameCompletions(uint32_t start, uint32_t count,
                                   uint32_t timeout_ms) const {
        const uint32_t started_ms = millis();
        while (static_cast<uint32_t>(frame_complete_count_ - start) < count &&
               millis() - started_ms < timeout_ms) {
          delay(1);
        }
        return static_cast<uint32_t>(frame_complete_count_ - start) >= count;
      }

      esp_lcd_panel_handle_t panel_handle_ = nullptr;
      uint16_t* framebuffers_[2] = {nullptr, nullptr};
      uint8_t active_index_ = 0;
      uint8_t pending_index_ = 0;
      bool atomic_pending_ = false;
      bool storage_transition_ = false;
      bool canonical_fb0_valid_ = true;
      uint32_t atomic_started_ms_ = 0;
      const char* atomic_reason_ = "none";
      volatile uint32_t frame_complete_count_ = 0;
      volatile bool restart_one_shot_armed_ = false;
      volatile bool restart_vsync_seen_ = false;
      volatile uint32_t restart_eof_baseline_ = 0;
      bool sliding_ = false;
      bool slide_offered_ = false;
    };
    }  // namespace

    static WaveshareS3Lcd7AtomicDisplay* g_gfx = nullptr;
    static bool g_display_ready = false;
    static bool g_backlight_on = true;
    static uint16_t g_storage_write_depth = 0;
    static bool g_storage_blackout_active = false;
    static bool g_storage_restart_required = false;

    static bool writeCh32Reg(uint8_t reg, uint8_t value);

    static bool g_wire_ready = false;
    static bool g_ch32_ready = false;
    static bool g_sd_ready = false;

    static uint8_t currentCh32Outputs()
    {
        return g_sd_ready
            ? static_cast<uint8_t>(kCh32OutputsIdle & ~kCh32PinSdCs)
            : kCh32OutputsIdle;
    }

    static void ensureCh32Ready()
    {
        if (!g_wire_ready) {
            Wire.begin(kTouchSda, kTouchScl, kTouchFrequency);
            g_wire_ready = true;
        }
        if (!g_ch32_ready) {
            if (writeCh32Reg(kCh32RegDirection, 0xFF) &&
                writeCh32Reg(kCh32RegOutput, currentCh32Outputs())) {
                g_ch32_ready = true;
            }
        }
    }

    // The CH32V003 dims the backlight: register 0x05 is an active-low PWM, 0xFF
    // is off. It takes 8 to 247; at 0x00 its timer blanks.
    static void applyBacklight(bool on)
    {
        ensureCh32Ready();

        uint8_t pwm = 0xFF;
        if (on && g_brightness > 0) {
            const uint8_t clamped = std::clamp<uint8_t>(g_brightness, 8, 247);
            pwm = static_cast<uint8_t>(255U - clamped);
        }

        if (!writeCh32Reg(kCh32RegPwm, pwm)) {
            delay(2);
            writeCh32Reg(kCh32RegPwm, pwm);
        }
        g_backlight_on = on;
    }

    static bool initDisplay()
    {
        if (g_display_ready) {
            return true;
        }
        g_gfx = new WaveshareS3Lcd7AtomicDisplay(0, nullptr);
        if (!g_gfx || !g_gfx->begin()) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7B] RGB display init failed");
            return false;
        }
        g_gfx->fillScreen(0x0000);
        g_display_ready = true;
        Serial.printf(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7B] Display ready, "
            "PCLK=%u MHz, bounce=%u px, PSRAM free=%u KB\n",
            static_cast<unsigned>(EXAMPLE_LCD_RGB_TIMING_FREQ_HZ / 1000000),
            static_cast<unsigned>(EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE),
            static_cast<unsigned>(
                heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        return true;
    }


    bool init()
    {
        if (g_display_ready) {
            return true;
        }

        Serial.println(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7B] Initialising board...");
#if defined(HOMETILES_S3_LCD7_TOUCH_DIAG)
        Serial0.begin(115200);
        Serial0.println("[DIAG] UART0 touch/RGB diagnostic logging enabled");
#endif

        // Mount/format LittleFS before the RGB peripheral starts scanning
        // PSRAM, like the other ESP32-S3 RGB profiles.
        if (!initLittleFS()) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7B] LittleFS init failed");
        }

        // The first Wi-Fi start after an erased NVS performs a full RF
        // calibration and commits roughly 2 KB of PHY data. Do that one-time
        // flash write before RGB/GDMA starts.
        auto* phy_calibration = static_cast<esp_phy_calibration_data_t*>(
            heap_caps_malloc(sizeof(esp_phy_calibration_data_t),
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        esp_err_t phy_load_err =
            phy_calibration ? esp_phy_load_cal_data_from_nvs(phy_calibration)
                            : ESP_ERR_NO_MEM;
        if (phy_load_err != ESP_OK) {
            WiFi.persistent(false);
            if (WiFi.mode(WIFI_STA)) {
                WiFi.mode(WIFI_OFF);
            }
        }
        if (phy_calibration) {
            heap_caps_free(phy_calibration);
        }

        return initDisplay();
    }


    void update()
    {
        if (g_gfx) {
            g_gfx->service();
#if HT7_REFILL_TIMING
            logRefillTiming();
#endif
        }
    }


    static uint8_t effectiveRotation()
    {
        if (g_upright) {
            if (g_rotation == 1 || g_rotation == 3) {
                return g_rotation;
            }
            // A portrait layout cannot fit the landscape panel without a
            // quarter turn; keep it usable even if the stored value is 0/180.
            return (g_rotation == 2) ? 1 : 3;
        }
        return (g_rotation == 2) ? 2 : 0;
    }


    static void releaseRotateBuffer()
    {
        if (g_rotate_buffer) {
            heap_caps_free(g_rotate_buffer);
            g_rotate_buffer = nullptr;
            g_rotate_buffer_pixels = 0;
        }
    }


    static bool ensureRotateBuffer()
    {
        if (g_rotate_buffer) {
            return true;
        }
        g_rotate_buffer = static_cast<uint16_t*>(heap_caps_malloc(
            kRotateScratchPixels * sizeof(uint16_t),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!g_rotate_buffer) {
            return false;
        }
        g_rotate_buffer_pixels = kRotateScratchPixels;
        return true;
    }


    static void updateRotationResources()
    {
        const uint8_t rot = effectiveRotation();
        // Portrait 90/270 transposes the flush through the scratch; the
        // landscape orientations go straight into the framebuffer.
        const bool needs_scratch = g_upright && (rot == 1 || rot == 3);
        if (needs_scratch) {
            if (!ensureRotateBuffer()) {
                Serial.println(
                    "[Device/Waveshare ESP32-S3-Touch-LCD-7B] "
                    "rotate buffer allocation failed; using line fallback");
            }
        } else {
            releaseRotateBuffer();
        }
    }


    // The UI's connection to the pages that follow the finger. They lie in the
    // panel as the flush below turns them.
    static void useSlides()
    {
        display_slide::use(rgb_bounce_slide::engine(
            [](PageWay) { return g_display_ready && g_gfx && g_gfx->slideReady(); },
            [](PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
                if (!g_display_ready || !g_gfx) return false;
                const uint8_t rot = effectiveRotation();
                rgb_bounce_slide::Start start;
                start.way = way;
                start.lies = (rot & 1) == 0;
                start.flipped = (rot & 2) != 0;
                start.head = head;
                start.strip = strip;
                start.background = background;
                start.edge = edge;
                return g_gfx->beginSlide(start);
            },
            [](bool forward) { if (g_gfx) g_gfx->endSlide(forward); },
            [] { return g_gfx && g_gfx->sliding(); }));
    }

    static void offerSlides()
    {
        display_slide::offer([] { return g_gfx && g_gfx->startSlides(); });
    }


    // Portrait 600x1024 -> panel 1024x600. The source area is transposed into
    // the panel's row-major scan order; the strip scratch keeps one
    // draw_bitmap per band. The fallback is one panel row at a time.
    static void pushRotatedPortrait(
        int32_t x,
        int32_t y,
        int32_t w,
        int32_t h,
        const uint16_t* data,
        uint8_t rot)
    {
        const int32_t panel_w = EXAMPLE_LCD_WIDTH;
        const int32_t panel_h = EXAMPLE_LCD_HEIGHT;

        if (!g_rotate_buffer || g_rotate_buffer_pixels == 0) {
            for (int32_t j = 0; j < w; ++j) {
                for (int32_t i = 0; i < h; ++i) {
                    const int32_t u = (rot == 3) ? (w - 1 - j) : j;
                    const int32_t v = (rot == 3) ? i : (h - 1 - i);
                    g_rotate_line[i] = data[v * w + u];
                }
                const int32_t px = (rot == 3) ? y : (panel_w - y - h);
                const int32_t py = (rot == 3)
                    ? (panel_h - x - w + j)
                    : (x + j);
                g_gfx->writeRect(px, py, px + h, py + 1, g_rotate_line);
            }
            return;
        }

        int32_t strip = static_cast<int32_t>(
            g_rotate_buffer_pixels / static_cast<size_t>(w));
        if (strip < 1) {
            strip = 1;
        }
        if (strip > h) {
            strip = h;
        }
        for (int32_t row = 0; row < h; row += strip) {
            const int32_t rows = std::min(strip, h - row);
            uint16_t* dst = g_rotate_buffer;
            for (int32_t u = 0; u < w; ++u) {
                for (int32_t v = 0; v < rows; ++v) {
                    const uint16_t px = data[(row + v) * w + u];
                    const size_t index = (rot == 3)
                        ? static_cast<size_t>(w - 1 - u) * rows + v
                        : static_cast<size_t>(u) * rows + (rows - 1 - v);
                    dst[index] = px;
                }
            }
            const int32_t sy = y + row;
            const int32_t dx = (rot == 3)
                ? sy
                : (panel_w - sy - rows);
            const int32_t dy = (rot == 3)
                ? (panel_h - x - w)
                : x;
            g_gfx->writeRect(dx, dy, dx + rows, dy + w, dst);
        }
    }


    // Landscape 1024x600 flipped for 180 degrees.
    static void pushRotatedLandscape180(
        int32_t x,
        int32_t y,
        int32_t w,
        int32_t h,
        const uint16_t* data)
    {
        const int32_t dx = EXAMPLE_LCD_WIDTH - x - w;
        const int32_t dy = EXAMPLE_LCD_HEIGHT - y - h;
        g_gfx->writeTurned(dx, dy, dx + w, dy + h, data);
    }


    void displayPushPixels(
        int32_t x,
        int32_t y,
        int32_t w,
        int32_t h,
        const uint16_t* data)
    {
        const int32_t logical_w = g_upright ? EXAMPLE_LCD_HEIGHT : EXAMPLE_LCD_WIDTH;
        const int32_t logical_h = g_upright ? EXAMPLE_LCD_WIDTH : EXAMPLE_LCD_HEIGHT;
        if (!g_display_ready || !g_gfx || !data || w <= 0 || h <= 0 ||
            x < 0 || y < 0 ||
            x + w > logical_w ||
            y + h > logical_h) {
            return;
        }

        const uint8_t rot = effectiveRotation();
        const bool portrait = g_upright && (rot == 1 || rot == 3);
        // The panel's rows the area lies in.
        const int32_t rows = portrait ? w : h;
        const int32_t first_row =
            portrait ? (rot == 3 ? EXAMPLE_LCD_HEIGHT - x - w : x)
                     : (rot == 2 ? EXAMPLE_LCD_HEIGHT - y - h : y);
        rgb_readout::beforeWrite(first_row, rows, w * h);
        const uint32_t started_us = micros();
        if (portrait) {
            pushRotatedPortrait(x, y, w, h, data, rot);
        } else if (rot == 2) {
            pushRotatedLandscape180(x, y, w, h, data);
        } else {
            g_gfx->writeRect(x, y, x + w, y + h, data);
        }
        rgb_readout::afterWrite(w * h, micros() - started_us);
    }


    void displayPushPixelsDMA(
        int32_t x,
        int32_t y,
        int32_t w,
        int32_t h,
        const uint16_t* data)
    {
        displayPushPixels(x, y, w, h, data);
    }


    bool displayTryFullFramePreview(
        int32_t,
        int32_t,
        int32_t,
        int32_t,
        int32_t,
        const uint16_t*,
        size_t,
        bool)
    {
        return false;
    }


    bool displayBeginAtomicFrame(const char* reason)
    {
        return g_display_ready && g_gfx && g_gfx->beginAtomicFrame(reason);
    }


    void displayWaitDMA()
    {
    }


    void displayFillScreen(uint16_t color)
    {
        if (g_display_ready && g_gfx) {
            g_gfx->fillScreen(color);
        }
    }


    void displaySetRotation(uint8_t rotation)
    {
        g_rotation = rotation & 0x03;
        updateRotationResources();
        HT7_DIAG("[DIAG] display rotation=%u upright=%d effective=%u\n",
                 static_cast<unsigned>(g_rotation), g_upright ? 1 : 0,
                 static_cast<unsigned>(effectiveRotation()));
    }


    void displaySetUpright(bool upright)
    {
        g_upright = upright;
        updateRotationResources();
        HT7_DIAG("[DIAG] display upright=%d rotation=%u effective=%u\n",
                 g_upright ? 1 : 0, static_cast<unsigned>(g_rotation),
                 static_cast<unsigned>(effectiveRotation()));
    }


    void setBrightness(uint8_t value)
    {
        g_brightness = value;
        applyBacklight(value != 0);
    }


    uint8_t getBrightness()
    {
        return g_brightness;
    }


    static bool writeCh32Reg(uint8_t reg, uint8_t value)
    {
        Wire.beginTransmission(kCh32Address);
        Wire.write(reg);
        Wire.write(value);
        return Wire.endTransmission() == 0;
    }


    static void resetTouchController()
    {
        ensureCh32Ready();

        pinMode(kTouchIntPin, OUTPUT);
        digitalWrite(kTouchIntPin, LOW);
        delay(10);

        const bool reset_low = writeCh32Reg(
            kCh32RegOutput,
            static_cast<uint8_t>(currentCh32Outputs() & ~kCh32PinTouchReset));
        delay(100);
        const bool reset_high = writeCh32Reg(
            kCh32RegOutput, currentCh32Outputs());
        delay(200);

        pinMode(kTouchIntPin, INPUT);
        if (!reset_low || !reset_high) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7B] "
                "touch: GT911 reset pulse failed");
        }
        HT7_DIAG("[DIAG] ch32 reset low=%d high=%d\n",
                reset_low ? 1 : 0, reset_high ? 1 : 0);
    }



    static bool writeTouchRegister(uint16_t reg, uint8_t value)
    {
        if (!g_touch_address) {
            return false;
        }

        Wire.beginTransmission(g_touch_address);
        Wire.write(static_cast<uint8_t>(reg >> 8));
        Wire.write(static_cast<uint8_t>(reg & 0xFF));
        Wire.write(value);
        return Wire.endTransmission() == 0;
    }


    static bool readTouchRegisters(uint16_t reg, uint8_t* data, size_t len)
    {
        if (!g_touch_address || !data || len == 0 || len > 32) {
            return false;
        }

        Wire.beginTransmission(g_touch_address);
        Wire.write(static_cast<uint8_t>(reg >> 8));
        Wire.write(static_cast<uint8_t>(reg & 0xFF));
        if (Wire.endTransmission(false) != 0) {
            return false;
        }

        const int received =
            Wire.requestFrom(static_cast<int>(g_touch_address),
                             static_cast<int>(len));
        if (received != static_cast<int>(len)) {
            while (Wire.available()) {
                Wire.read();
            }
            return false;
        }

        for (size_t i = 0; i < len; ++i) {
            data[i] = static_cast<uint8_t>(Wire.read());
        }
        return true;
    }


    static bool probeTouchAddress(uint8_t address)
    {
        Wire.beginTransmission(address);
        if (Wire.endTransmission() != 0) {
            HT7_DIAG("[DIAG] probe 0x%02X no ack\n",
                     static_cast<unsigned>(address));
            return false;
        }

        g_touch_address = address;
        uint8_t product_id[4] = {};
        if (!readTouchRegisters(kTouchProductIdRegister, product_id,
                                sizeof(product_id))) {
            HT7_DIAG("[DIAG] probe 0x%02X id read failed\n",
                     static_cast<unsigned>(address));
            g_touch_address = 0;
            return false;
        }

        Serial.printf(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7B] "
            "touch: GT911 at 0x%02X, id=%c%c%c%c\n",
            static_cast<unsigned>(address),
            product_id[0],
            product_id[1],
            product_id[2],
            product_id[3]
        );
        HT7_DIAG("[DIAG] probe 0x%02X ok id=%c%c%c%c\n",
                 static_cast<unsigned>(address),
                 product_id[0], product_id[1], product_id[2], product_id[3]);
        return true;
    }


    static bool initTouch()
    {
        if (!kTouchEnabled) {
            return false;
        }
        if (g_touch_ready) {
            return true;
        }

        ensureCh32Ready();
        HT7_DIAG("[DIAG] touch init: wire begin\n");
        delay(100);
        resetTouchController();

        if (!probeTouchAddress(kTouchAddressPrimary) &&
            !probeTouchAddress(kTouchAddressAlternate)) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7B] "
                "touch: GT911 not found at 0x5D/0x14");
            HT7_DIAG("[DIAG] touch init: GT911 not found\n");
            return false;
        }

        writeTouchRegister(kTouchStatusRegister, 0);
        g_touch_active = false;
        g_touch_ready = true;
        Serial.println(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7B] touch: ready");
        HT7_DIAG("[DIAG] touch init: ready addr=0x%02X\n",
                 static_cast<unsigned>(g_touch_address));
        return true;
    }


    static void mapTouch(uint16_t raw_x, uint16_t raw_y, int16_t& x, int16_t& y)
    {
        // The controller reports the panel's native 1024x600 point. Map it to
        // the logical UI exactly opposite to the flush rotation, so the point
        // the user sees under the finger is the point LVGL receives.
        const int32_t px = std::min<int32_t>(
            raw_x, EXAMPLE_LCD_WIDTH - 1);
        const int32_t py = std::min<int32_t>(
            raw_y, EXAMPLE_LCD_HEIGHT - 1);
        const uint8_t rot = effectiveRotation();
        int32_t ux = px;
        int32_t uy = py;
        if (g_upright) {
            if (rot == 3) {
                ux = (EXAMPLE_LCD_HEIGHT - 1) - py;
                uy = px;
            } else {
                ux = py;
                uy = (EXAMPLE_LCD_WIDTH - 1) - px;
            }
        } else if (rot == 2) {
            ux = (EXAMPLE_LCD_WIDTH - 1) - px;
            uy = (EXAMPLE_LCD_HEIGHT - 1) - py;
        }
        const int32_t max_x = g_upright ? 599 : 1023;
        const int32_t max_y = g_upright ? 1023 : 599;
        x = static_cast<int16_t>(std::clamp<int32_t>(ux, 0, max_x));
        y = static_cast<int16_t>(std::clamp<int32_t>(uy, 0, max_y));
    }


    bool getTouch(int16_t& x, int16_t& y)
    {
        if (!g_touch_ready && !initTouch()) {
            return false;
        }

        const auto return_held_point = [&]() {
            if (!g_touch_active) {
                return false;
            }
            x = g_touch_last_x;
            y = g_touch_last_y;
            return true;
        };
        const auto return_held_or_fail_safe = [&](uint8_t& error_streak) {
            if (error_streak < UINT8_MAX) {
                ++error_streak;
            }
            if (!g_touch_active || error_streak < kTouchErrorReleaseThreshold) {
                return return_held_point();
            }
            g_touch_active = false;
            g_touch_status_error_streak = 0;
            g_touch_point_error_streak = 0;
            return false;
        };

        uint8_t status = 0;
        if (!readTouchRegisters(kTouchStatusRegister, &status, 1)) {
#if defined(HOMETILES_S3_LCD7_TOUCH_DIAG)
            static uint32_t last_status_error_ms = 0;
            const uint32_t now = millis();
            if (!last_status_error_ms || now - last_status_error_ms >= 1000U) {
                last_status_error_ms = now ? now : 1;
                HT7_DIAG("[DIAG] touch status read failed\n");
            }
#endif
            return return_held_or_fail_safe(g_touch_status_error_streak);
        }
        g_touch_status_error_streak = 0;
        if ((status & 0x80) == 0) {
#if defined(HOMETILES_S3_LCD7_TOUCH_DIAG)
            static uint32_t last_held_ms = 0;
            const uint32_t now = millis();
            if (!last_held_ms || now - last_held_ms >= 1000U) {
                last_held_ms = now ? now : 1;
                HT7_DIAG("[DIAG] touch held active=%d x=%d y=%d status=0x%02X\n",
                         g_touch_active ? 1 : 0, g_touch_last_x, g_touch_last_y,
                         static_cast<unsigned>(status));
            }
#endif
            // Bit 7 means "new coordinate frame ready", not "finger down".
            return return_held_point();
        }

        const uint8_t points = status & 0x0F;
        if (points == 0) {
            HT7_DIAG("[DIAG] touch release status=0x%02X\n",
                     static_cast<unsigned>(status));
            writeTouchRegister(kTouchStatusRegister, 0);
            g_touch_active = false;
            g_touch_point_error_streak = 0;
            return false;
        }
        if (points > 5) {
            HT7_DIAG("[DIAG] touch too many points=%u status=0x%02X\n",
                     static_cast<unsigned>(points), static_cast<unsigned>(status));
            writeTouchRegister(kTouchStatusRegister, 0);
            return return_held_or_fail_safe(g_touch_point_error_streak);
        }

        uint8_t point[8] = {};
        const bool read_ok =
            readTouchRegisters(kTouchPointRegister, point, sizeof(point));
        writeTouchRegister(kTouchStatusRegister, 0);
        if (!read_ok) {
            HT7_DIAG("[DIAG] touch point read failed status=0x%02X\n",
                     static_cast<unsigned>(status));
            return return_held_or_fail_safe(g_touch_point_error_streak);
        }

        const uint16_t raw_x =
            static_cast<uint16_t>(point[1] | (point[2] << 8));
        const uint16_t raw_y =
            static_cast<uint16_t>(point[3] | (point[4] << 8));
        if (raw_x >= EXAMPLE_LCD_WIDTH || raw_y >= EXAMPLE_LCD_HEIGHT) {
            HT7_DIAG("[DIAG] touch out of range raw=(%u,%u) status=0x%02X\n",
                     static_cast<unsigned>(raw_x), static_cast<unsigned>(raw_y),
                     static_cast<unsigned>(status));
            return return_held_or_fail_safe(g_touch_point_error_streak);
        }

        g_touch_point_error_streak = 0;
        mapTouch(raw_x, raw_y, x, y);
#if defined(HOMETILES_S3_LCD7_TOUCH_DIAG)
        static uint32_t last_point_ms = 0;
        const uint32_t now = millis();
        if (!last_point_ms || now - last_point_ms >= 200U) {
            last_point_ms = now ? now : 1;
            HT7_DIAG("[DIAG] touch point raw=(%u,%u) mapped=(%d,%d) status=0x%02X\n",
                     static_cast<unsigned>(raw_x), static_cast<unsigned>(raw_y),
                     static_cast<int>(x), static_cast<int>(y),
                     static_cast<unsigned>(status));
        }
#endif
        if (!g_touch_active) {
            touch_direct_log::started(readTouchRegisters, raw_x, raw_y);
        }
        g_touch_last_x = x;
        g_touch_last_y = y;
        g_touch_active = true;
        return true;
    }


    void displaySleep()
    {
        applyBacklight(false);
    }


    // Dark when the brightness is 0: waking from sleep shows nothing until the
    // new picture is there (PowerManager::wakeFromDisplaySleep).
    void displayWake()
    {
        applyBacklight(g_brightness != 0);
    }


    void displayWakeDark()
    {
        applyBacklight(false);
    }


    void displayPowerSaveOn()
    {
        displaySleep();
    }


    void displayPowerSaveOff()
    {
        displayWake();
    }


    void displayWaitDisplay()
    {
        if (g_display_ready && g_gfx) {
            g_gfx->commitAtomicFrame();
        }
    }


    void prepareForRestart()
    {
        applyBacklight(false);
        if (g_display_ready && g_gfx) {
            g_gfx->fillScreen(0x0000);
            g_gfx->flush(true);
        }
        if (g_sd_ready) {
            SD.end();
            g_sd_ready = false;
            writeCh32Reg(kCh32RegOutput, currentCh32Outputs());
        }
        delay(20);
    }


    bool initSDCard()
    {
        static SPIClass sd_spi(FSPI);
        if (g_sd_ready && SD.cardType() != CARD_NONE) {
            return true;
        }

        ensureCh32Ready();

        // The card's chip select is EXIO4 of the CH32V003. A card enters SPI
        // mode after at least 74 clocks without it.
        writeCh32Reg(kCh32RegOutput, kCh32OutputsIdle);
        sd_spi.begin(kSdSck, kSdMiso, kSdMosi, -1);
        sd_spi.beginTransaction(SPISettings(400000U, MSBFIRST, SPI_MODE0));
        for (int i = 0; i < 10; ++i) {
            sd_spi.transfer(0xFF);
        }
        sd_spi.endTransaction();

        // It is the only device on these lines and stays selected. SD.begin()
        // needs a GPIO as chip select and gets one that nothing uses.
        writeCh32Reg(kCh32RegOutput,
                     static_cast<uint8_t>(kCh32OutputsIdle & ~kCh32PinSdCs));
        delay(5);

        if (!SD.begin(kSdUnusedCs, sd_spi, kSdFrequency)) {
            writeCh32Reg(kCh32RegOutput, kCh32OutputsIdle);
            g_sd_ready = false;
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7B] SD card mount failed");
            return false;
        }

        g_sd_ready = true;
        Serial.printf(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7B] SD card mounted (%llu MB)\n",
            SD.cardSize() / (1024ULL * 1024ULL));
        return true;
    }


    bool storageReady()
    {
        return g_littlefs_ready;
    }

    fs::FS& storageFS()
    {
        return LittleFS;
    }


    // The stock Arduino SDK has neither PSRAM XIP nor 64-byte cache lines, so
    // the RGB stream is not safe across a main-flash write. As on the other
    // ESP32-S3 RGB profiles the write is hidden behind a dark backlight, the
    // picture is moved to framebuffer 0 first and the driver is restarted
    // once afterwards.
    void storageWriteBegin()
    {
        if (g_storage_write_depth < UINT16_MAX) {
            ++g_storage_write_depth;
        }
        if (g_storage_write_depth != 1 || !g_display_ready) {
            return;
        }

        g_storage_restart_required = true;
        if (g_backlight_on) {
            g_storage_blackout_active = true;
            applyBacklight(false);
            delay(2);
        }
        if (g_gfx && !g_gfx->canonicalizeForStorage()) {
            Serial.println(
                "[Display/S3] Failed to canonicalize framebuffer before flash write");
        }
    }


    void storageWriteEnd()
    {
        if (g_storage_write_depth == 0) {
            return;
        }
        --g_storage_write_depth;
        if (g_storage_write_depth != 0) {
            return;
        }

        const bool restart_required = g_storage_restart_required;
        const bool restore_backlight = g_storage_blackout_active;
        g_storage_restart_required = false;
        g_storage_blackout_active = false;

        if (restart_required) {
            uint32_t restart_wait_ms = 0;
            const esp_err_t restart_result =
                g_gfx ? g_gfx->restartAfterStorage(restart_wait_ms)
                      : ESP_ERR_INVALID_STATE;
            if (restart_result != ESP_OK) {
                Serial.printf(
                    "[Display/S3] RGB restart after flash write failed: %s (0x%X)\n",
                    esp_err_to_name(restart_result),
                    static_cast<unsigned>(restart_result));
            }
        }

        if (restore_backlight) {
            applyBacklight(true);
        }
    }


    bool sdReady()
    {
        return g_sd_ready;
    }


    fs::FS& sdFS()
    {
        return SD;
    }


    bool suspendSDCardForNetworkTransition()
    {
        return false;
    }


    bool resumeSDCardAfterNetworkTransition()
    {
        return false;
    }


    bool initLittleFS()
    {
        if (g_littlefs_ready) {
            return true;
        }

        g_littlefs_ready = LittleFS.begin(
            true,
            "/littlefs",
            10,
            "spiffs"
        );

        return g_littlefs_ready;
    }


    void migrateStorageFromSD()
    {
    }

} // namespace DeviceWaveshareS3TouchLCD7B

#endif  // DEVICE_WAVESHARE_S3_TOUCH_LCD_7B

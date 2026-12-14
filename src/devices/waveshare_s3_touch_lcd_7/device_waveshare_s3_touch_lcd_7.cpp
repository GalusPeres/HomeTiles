#include "src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.h"

#include <Arduino.h>
#include <LittleFS.h>
#include "waveshare_lcd_port.h"

#include <Wire.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>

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

namespace DeviceWaveshareS3TouchLCD7 {

    static esp_lcd_panel_handle_t g_panel = nullptr;
    static uint8_t g_brightness = 255;
    static bool g_littlefs_ready = false;

    // Software rotation. The RGB panel has no hardware rotation: the flush
    // is transposed into the panel's fixed 800x480 scan order. An upright
    // layout is 480x800; 90/270 turn it into the panel, 180 flips the
    // landscape UI. The touch mapping uses the same effective rotation.
    static uint8_t g_rotation = 0;
    static bool g_upright = false;
    static uint16_t* g_rotate_buffer = nullptr;
    static size_t g_rotate_buffer_pixels = 0;
    static constexpr size_t kRotateScratchPixels = 480U * 200U;

    // Two framebuffers, as on every other ESP32-S3 RGB profile: the panel
    // scans one, the UI is drawn into the other and displayWaitDisplay()
    // switches them at the frame boundary, so a redraw never tears.
    static uint16_t* g_framebuffers[2] = {nullptr, nullptr};
    static uint16_t* g_framebuffer = nullptr;
    static uint8_t g_displayedBuffer = 0;
    static bool g_frameOpen = false;
    static bool g_frameDrawn = false;
    static constexpr size_t kFramePixels =
        static_cast<size_t>(EXAMPLE_LCD_WIDTH) * EXAMPLE_LCD_HEIGHT;


    // Writes the CPU cache back to the PSRAM framebuffer, in parts: a long
    // window without interrupts starves the panel's bounce-buffer refill.
    static void syncRows(uint16_t* buffer, int32_t y, int32_t rows)
    {
        constexpr int32_t kMaxRowsPerSync = 16;
        for (int32_t row = y; row < y + rows; row += kMaxRowsPerSync) {
            const int32_t part = std::min(kMaxRowsPerSync, y + rows - row);
            esp_cache_msync(
                buffer + static_cast<size_t>(row) * EXAMPLE_LCD_WIDTH,
                static_cast<size_t>(part) * EXAMPLE_LCD_WIDTH * sizeof(uint16_t),
                ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        }
    }


    // The start of a frame: the drawn buffer becomes a copy of the picture
    // on the glass, so areas this frame does not change keep their content.
    static void beginFrame()
    {
        g_framebuffer = g_framebuffers[g_displayedBuffer == 0 ? 1 : 0];
        if (!g_framebuffer) {
            return;
        }
        memcpy(g_framebuffer, g_framebuffers[g_displayedBuffer],
               kFramePixels * sizeof(uint16_t));
        syncRows(g_framebuffer, 0, EXAMPLE_LCD_HEIGHT);
        g_frameOpen = true;
    }


    // Copies a row-major block in panel coordinates (end exclusive) into the
    // drawn framebuffer. The rotation paths call it with transposed data.
    static void writePanelRect(
        int32_t x0, int32_t y0, int32_t x1, int32_t y1, const void* data)
    {
        if (!g_framebuffers[0] || !g_framebuffers[1] || !data ||
            x0 < 0 || y0 < 0 || x1 > EXAMPLE_LCD_WIDTH ||
            y1 > EXAMPLE_LCD_HEIGHT || x1 <= x0 || y1 <= y0) {
            return;
        }
        if (!g_frameOpen) {
            beginFrame();
        }
        const int32_t w = x1 - x0;
        const uint16_t* src = static_cast<const uint16_t*>(data);
        for (int32_t row = y0; row < y1; ++row) {
            memcpy(g_framebuffer + static_cast<size_t>(row) * EXAMPLE_LCD_WIDTH + x0,
                   src, static_cast<size_t>(w) * sizeof(uint16_t));
            src += w;
        }
        syncRows(g_framebuffer, y0, y1 - y0);
        g_frameDrawn = true;
    }
    static uint16_t g_rotate_line[800];

    // Touch: GT911 on the CH422G/I2C0 bus (SDA 8, SCL 9). The official
    // Waveshare v9 demo uses the same bus and address 0x5D, and maps the
    // controller coordinates 1:1 onto the native 800x480 panel.
    static constexpr int8_t kTouchSda = 8;
    static constexpr int8_t kTouchScl = 9;
    static constexpr uint32_t kTouchFrequency = 400000;
    static constexpr uint8_t kTouchAddressPrimary = 0x5D;
    static constexpr uint8_t kTouchAddressAlternate = 0x14;
    static constexpr uint16_t kTouchProductIdRegister = 0x8140;
    static constexpr uint16_t kTouchStatusRegister = 0x814E;
    static constexpr uint16_t kTouchPointRegister = 0x814F;
    // The GT911 reset line is not a GPIO on this board. It is EXIO1 of the
    // CH422G IO expander, and the I2C address is latched on the rising edge of
    // that reset from the INT line (low -> 0x5D, high -> 0x14). The vendor
    // board configuration drives INT low during the reset pulse.
    static constexpr int8_t kTouchIntPin = 4;
    // CH422G is register-less and write-only for the outputs: each function is
    // a single data byte written to its own 7-bit address.
    static constexpr uint8_t kCh422gWriteSetAddress = 0x48 >> 1;  // WR_SET
    static constexpr uint8_t kCh422gWriteIoAddress = 0x70 >> 1;   // WR_IO
    static constexpr uint8_t kCh422gOutputsEnabled = 1 << 0;      // IO_OE
    static constexpr uint8_t kCh422gPinTouchReset = 1 << 1;       // EXIO1
    static constexpr uint8_t kCh422gOutputsIdle = 0xFF;
    // Keep a held point across normal GT911 "no new frame" polls, but do not
    // let a broken I2C/data path leave LVGL pressed forever. At the 8 ms input
    // period, 16 consecutive real errors give the bus roughly 128 ms to recover.
    static constexpr uint8_t kTouchErrorReleaseThreshold = 16;

    // The GT911 reset sequence drives the CH422G outputs (TP_RST, LCD_BL,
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

    // Vendor RGB pin map and timings. This profile drives the RGB peripheral
    // directly instead of through ESP32_Display_Panel: that library depends on
    // ESP32_IO_Expander, whose port sources install the legacy I2C driver and
    // abort at boot because the touch bus uses the new driver. The direct
    // configuration matches what the library built for this panel (64-byte
    // DMA bursts) plus the vendor timing flags, with two framebuffers in
    // PSRAM like the other ESP32-S3 RGB profiles.
    static bool create_waveshare_panel()
    {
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

        Serial.printf(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7] LCD config: "
            "PCLK=%u MHz, bounce=%u px (%u lines), pclk_active_neg=1\n",
            static_cast<unsigned>(EXAMPLE_LCD_RGB_TIMING_FREQ_HZ / 1000000),
            static_cast<unsigned>(EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE),
            static_cast<unsigned>(
                EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE / EXAMPLE_LCD_WIDTH));

        esp_err_t err = esp_lcd_new_rgb_panel(&config, &g_panel);
        if (err != ESP_OK) {
            Serial.printf(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                "esp_lcd_new_rgb_panel failed: %s\n",
                esp_err_to_name(err));
            g_panel = nullptr;
            return false;
        }

        err = esp_lcd_panel_reset(g_panel);
        if (err != ESP_OK) {
            Serial.printf(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                "esp_lcd_panel_reset failed: %s\n",
                esp_err_to_name(err));
            esp_lcd_panel_del(g_panel);
            g_panel = nullptr;
            return false;
        }

        err = esp_lcd_panel_init(g_panel);
        if (err != ESP_OK) {
            Serial.printf(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                "esp_lcd_panel_init failed: %s\n",
                esp_err_to_name(err));
            esp_lcd_panel_del(g_panel);
            g_panel = nullptr;
            return false;
        }

        // panel_init() starts the stream and enables the VSYNC interrupt.
        // Keep it enabled: the ESP-IDF 6.1 driver restarts the DMA channel on
        // every VSYNC and resets the bounce-buffer index, which repairs a
        // lost DMA EOF. Masking it was what left the picture wrapped;
        // the earlier touch failure was the touch rotation mismatch, not this
        // short ISR.
        return true;
    }


    bool init()
    {
        if (g_panel) {
            return true;
        }

        Serial.println(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7] Initialising board...");
#if defined(HOMETILES_S3_LCD7_TOUCH_DIAG)
        Serial0.begin(115200);
        Serial0.println("[DIAG] UART0 touch/RGB diagnostic logging enabled");
#endif

        if (!create_waveshare_panel()) {
            return false;
        }

        // The ST7262 reports display on/off support; without a DISP GPIO this
        // is a no-op on the RGB peripheral.
        esp_lcd_panel_disp_on_off(g_panel, true);

        // Asking for more buffers than the driver allocated writes out of
        // bounds, so both must exist before anything is drawn.
        void* fb0 = nullptr;
        void* fb1 = nullptr;
        if (esp_lcd_rgb_panel_get_frame_buffer(g_panel, 2, &fb0, &fb1) != ESP_OK ||
            !fb0 || !fb1) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] No framebuffers");
            esp_lcd_panel_del(g_panel);
            g_panel = nullptr;
            return false;
        }
        g_framebuffers[0] = static_cast<uint16_t*>(fb0);
        g_framebuffers[1] = static_cast<uint16_t*>(fb1);
        g_displayedBuffer = 0;
        g_framebuffer = g_framebuffers[1];
        for (uint16_t* buffer : g_framebuffers) {
            memset(buffer, 0, kFramePixels * sizeof(uint16_t));
            syncRows(buffer, 0, EXAMPLE_LCD_HEIGHT);
        }

        // The stock ESP-IDF 6.1 driver restarts the DMA channel on every
        // VSYNC and resets the bounce-buffer index there; the earlier touch
        // failure was the touch rotation mismatch, not this short ISR.
        Serial.println(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7] LCD ready; "
            "VSYNC lost-EOF recovery enabled");

        if (!initLittleFS()) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] LittleFS init failed");
        }

        return true;
    }


    void update()
    {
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
        // Portrait 90/270 and landscape 180 all transpose/reverse the flush
        // through the scratch; only the identity orientation needs no buffer.
        const bool needs_scratch =
            (g_upright && (rot == 1 || rot == 3)) ||
            (!g_upright && rot == 2);
        if (needs_scratch) {
            if (!ensureRotateBuffer()) {
                Serial.println(
                    "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                    "rotate buffer allocation failed; using line fallback");
            }
        } else {
            releaseRotateBuffer();
        }
    }


    // Portrait 480x800 -> panel 800x480. The source area is transposed into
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
                writePanelRect(px, py, px + h, py + 1, g_rotate_line);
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
            writePanelRect(dx, dy, dx + rows, dy + w, dst);
        }
    }


    // Landscape 800x480 flipped for 180 degrees.
    static void pushRotatedLandscape180(
        int32_t x,
        int32_t y,
        int32_t w,
        int32_t h,
        const uint16_t* data)
    {
        const int32_t panel_w = EXAMPLE_LCD_WIDTH;
        const int32_t panel_h = EXAMPLE_LCD_HEIGHT;
        const int32_t dx = panel_w - x - w;
        const int32_t dy0 = panel_h - y - h;

        if (g_rotate_buffer && g_rotate_buffer_pixels > 0) {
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
                for (int32_t v = 0; v < rows; ++v) {
                    for (int32_t u = 0; u < w; ++u) {
                        dst[(rows - 1 - v) * w + (w - 1 - u)] =
                            data[(row + v) * w + u];
                    }
                }
                const int32_t dy = panel_h - y - row - rows;
                writePanelRect(dx, dy, dx + w, dy + rows, dst);
            }
            return;
        }

        for (int32_t v = 0; v < h; ++v) {
            for (int32_t u = 0; u < w; ++u) {
                g_rotate_line[u] = data[v * w + (w - 1 - u)];
            }
            const int32_t dest_y = dy0 + (h - 1 - v);
            writePanelRect(dx, dest_y, dx + w, dest_y + 1, g_rotate_line);
        }
    }


    void displayPushPixels(
        int32_t x,
        int32_t y,
        int32_t w,
        int32_t h,
        const uint16_t* data)
    {
        const int32_t logical_w = g_upright ? 480 : EXAMPLE_LCD_WIDTH;
        const int32_t logical_h = g_upright ? 800 : EXAMPLE_LCD_HEIGHT;
        if (!g_panel || !data || w <= 0 || h <= 0 ||
            x < 0 || y < 0 ||
            x + w > logical_w ||
            y + h > logical_h) {
            return;
        }

        const uint8_t rot = effectiveRotation();
        if (g_upright && (rot == 1 || rot == 3)) {
            pushRotatedPortrait(x, y, w, h, data, rot);
            return;
        }
        if (!g_upright && rot == 2) {
            pushRotatedLandscape180(x, y, w, h, data);
            return;
        }
        writePanelRect(x, y, x + w, y + h, data);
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


    bool displayBeginAtomicFrame(const char*)
    {
        return false;
    }


    void displayWaitDMA()
    {
    }


    void displayFillScreen(uint16_t color)
    {
        if (!g_panel) {
            return;
        }

        std::vector<uint16_t> line(EXAMPLE_LCD_WIDTH, color);

        for (int y = 0; y < EXAMPLE_LCD_HEIGHT; ++y) {
            writePanelRect(0,
                y,
                EXAMPLE_LCD_WIDTH,
                y + 1,
                line.data()
            );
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
    }


    uint8_t getBrightness()
    {
        return g_brightness;
    }


    // The CH422G is register-less: one data byte per function, written to a
    // distinct 7-bit address. Unlike the library helper, always send the full
    // byte, including zero bits, because a skipped write would leave the
    // outputs unchanged.
    static bool writeCh422gByte(uint8_t address, uint8_t value)
    {
        Wire.beginTransmission(address);
        Wire.write(value);
        return Wire.endTransmission() == 0;
    }


    // Vendor touch reset sequence: INT low, 10 ms, TP_RST low, 100 ms, TP_RST
    // high, 200 ms, release INT. The INT level at the rising reset edge selects
    // the GT911 address, and keeping it low selects 0x5D.
    static void resetTouchController()
    {
        // Keep every other CH422G output (LCD_RST, backlight, SD_CS, USB_SEL) at
        // the idle high level that already drives the working display.
        const bool enabled = writeCh422gByte(
            kCh422gWriteSetAddress, kCh422gOutputsEnabled);
        const bool idle = writeCh422gByte(
            kCh422gWriteIoAddress, kCh422gOutputsIdle);
        if (!enabled || !idle) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                "touch: CH422G write failed");
        }
        HT7_DIAG("[DIAG] ch422g enabled=%d idle=%d\n",
                 enabled ? 1 : 0, idle ? 1 : 0);

        pinMode(kTouchIntPin, OUTPUT);
        digitalWrite(kTouchIntPin, LOW);
        delay(10);

        const bool reset_low = writeCh422gByte(
            kCh422gWriteIoAddress,
            static_cast<uint8_t>(kCh422gOutputsIdle & ~kCh422gPinTouchReset));
        delay(100);
        const bool reset_high = writeCh422gByte(
            kCh422gWriteIoAddress, kCh422gOutputsIdle);
        delay(200);

        pinMode(kTouchIntPin, INPUT);
        if (!reset_low || !reset_high) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                "touch: GT911 reset pulse failed");
        }
        HT7_DIAG("[DIAG] ch422g reset low=%d high=%d\n",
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
            "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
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

        Wire.begin(kTouchSda, kTouchScl, kTouchFrequency);
        HT7_DIAG("[DIAG] touch init: wire begin\n");
        delay(100);
        resetTouchController();

        if (!probeTouchAddress(kTouchAddressPrimary) &&
            !probeTouchAddress(kTouchAddressAlternate)) {
            Serial.println(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                "touch: GT911 not found at 0x5D/0x14");
            HT7_DIAG("[DIAG] touch init: GT911 not found\n");
            return false;
        }

        writeTouchRegister(kTouchStatusRegister, 0);
        g_touch_active = false;
        g_touch_ready = true;
        Serial.println(
            "[Device/Waveshare ESP32-S3-Touch-LCD-7] touch: ready");
        HT7_DIAG("[DIAG] touch init: ready addr=0x%02X\n",
                 static_cast<unsigned>(g_touch_address));
        return true;
    }


    static void mapTouch(uint16_t raw_x, uint16_t raw_y, int16_t& x, int16_t& y)
    {
        // The controller reports the panel's native 800x480 point. Map it to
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
        const int32_t max_x = g_upright ? 479 : 799;
        const int32_t max_y = g_upright ? 799 : 479;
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
        g_touch_last_x = x;
        g_touch_last_y = y;
        g_touch_active = true;
        return true;
    }


    void displaySleep()
    {
    }


    void displayWake()
    {
    }


    void displayWakeDark()
    {
    }


    void displayPowerSaveOn()
    {
    }


    void displayPowerSaveOff()
    {
    }


    // Presents the drawn framebuffer: the driver takes it as the new scan
    // source at the next frame boundary. A frame that drew nothing must not
    // switch, or the panel would read a buffer the UI has not reached yet.
    void displayWaitDisplay()
    {
        if (!g_panel || !g_frameOpen || !g_frameDrawn) {
            g_frameOpen = false;
            return;
        }
        const uint8_t drawn = g_displayedBuffer == 0 ? 1 : 0;
        const esp_err_t err = esp_lcd_panel_draw_bitmap(
            g_panel, 0, 0, 1, 1, g_framebuffers[drawn]);
        if (err != ESP_OK) {
            Serial.printf(
                "[Device/Waveshare ESP32-S3-Touch-LCD-7] "
                "Buffer switch failed: %s\n", esp_err_to_name(err));
            return;
        }
        g_displayedBuffer = drawn;
        g_frameOpen = false;
        g_frameDrawn = false;
    }


    void prepareForRestart()
    {
    }


    bool initSDCard()
    {
        return false;
    }


    bool storageReady()
    {
        return g_littlefs_ready;
    }


    fs::FS& storageFS()
    {
        return LittleFS;
    }


    void storageWriteBegin()
    {
        // Flash writes may lose a DMA EOF while the cache is disabled. The
        // ESP-IDF 6.1 VSYNC ISR restarts the channel every frame and resets
        // the bounce-buffer index; no host-side storage resync is needed.
    }


    void storageWriteEnd()
    {
    }


    bool sdReady()
    {
        return false;
    }


    fs::FS& sdFS()
    {
        return LittleFS;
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

} // namespace DeviceWaveshareS3TouchLCD7

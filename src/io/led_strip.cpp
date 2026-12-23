#include "src/io/led_strip.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/rmt_tx.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <new>
#include <string.h>

namespace led_strip {
namespace {

using namespace led_effects;

// 10 MHz: a bit takes 12 ticks, 0.3 + 0.9 us for a 0 and 0.6 + 0.6 us for a
// 1. That suits the WS2812B, the WS2811 in its fast mode and the SK6812.
constexpr uint32_t kResolutionHz = 10000000;
constexpr uint32_t kFrameMs = 25;
constexpr uint32_t kFadeMs = 400;
constexpr uint32_t kSendMs = 50;

struct Strip {
  Model model = Model::Ws2812b;
  uint16_t count = 0;
  uint16_t supply_ma = 500;
  int8_t gpio = -1;
  rmt_channel_handle_t channel = nullptr;
  rmt_encoder_handle_t encoder = nullptr;
  uint8_t* frame = nullptr;
  uint32_t bytes = 0;
  // Handed over by set() under g_mux.
  Light target;
  bool changed = true;
  // What the strip shows on its way to the target.
  Color from_color, color;
  uint8_t from_level = 0, level = 0;
  uint32_t fade_start_ms = 0;
  uint32_t clock = 0;  // The effect's time, in 1/256 ms.
  uint32_t last_ms = 0;
  bool settled = false;
};

Strip* g_strips[kMaxStrips] = {};
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
// Held by the task while it draws and sends, by close() while it takes a
// strip away.
SemaphoreHandle_t g_lock = nullptr;
TaskHandle_t g_task = nullptr;

Strip* strip_at(int8_t slot) {
  return slot >= 0 && slot < kMaxStrips ? g_strips[slot] : nullptr;
}

void send(Strip& strip) {
  rmt_transmit_config_t config{};
  rmt_transmit(strip.channel, strip.encoder, strip.frame, strip.bytes, &config);
}

// One frame; true while more frames must follow.
bool draw(Strip& strip, uint32_t now) {
  Light target;
  bool changed;
  portENTER_CRITICAL(&g_mux);
  target = strip.target;
  changed = strip.changed;
  strip.changed = false;
  portEXIT_CRITICAL(&g_mux);
  if (changed) {
    strip.from_color = strip.color;
    strip.from_level = strip.level;
    strip.fade_start_ms = now;
  }
  const uint32_t passed = now - strip.fade_start_ms;
  const uint8_t part = passed >= kFadeMs ? 255 : static_cast<uint8_t>(passed * 255 / kFadeMs);
  strip.level = mix(strip.from_level, target.on ? target.brightness : 0, part);
  strip.color = mix(strip.from_color, target.color, part);
  strip.clock += (now - strip.last_ms) * pace(target.speed);
  strip.last_ms = now;
  const bool effect = target.on && target.effect != Effect::Off;
  const bool moving = effect || part < 255;
  if (!changed && !moving && strip.settled) return false;
  strip.settled = !moving;

  // The frame is read while it is sent: wait for the last one first.
  rmt_tx_wait_all_done(strip.channel, kSendMs);
  const uint8_t per_led = bytesPerLed(strip.model);
  for (uint16_t i = 0; i < strip.count; ++i) {
    const Color color = effect ? pixel(target.effect, strip.color, i, strip.count, strip.clock >> 8) : strip.color;
    put(strip.model, color, strip.level, strip.frame + i * per_led);
  }
  limitCurrent(strip.frame, strip.bytes, strip.count, strip.supply_ma);
  send(strip);
  return moving;
}

void task(void*) {
  for (;;) {
    bool moving = false;
    xSemaphoreTake(g_lock, portMAX_DELAY);
    const uint32_t now = millis();
    for (Strip* strip : g_strips) {
      if (strip && draw(*strip, now)) moving = true;
    }
    xSemaphoreGive(g_lock);
    ulTaskNotifyTake(pdTRUE, moving ? pdMS_TO_TICKS(kFrameMs) : portMAX_DELAY);
  }
}

bool ensure_task() {
  if (g_task) return true;
  if (!g_lock) g_lock = xSemaphoreCreateMutex();
  // Its stack lies in PSRAM: the task only draws and hands frames over.
  return g_lock && xTaskCreatePinnedToCoreWithCaps(task, "led_strip", 3072, nullptr, 2, &g_task, 0,
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
}

void destroy(Strip* strip) {
  if (strip->channel) {
    rmt_disable(strip->channel);
    rmt_del_channel(strip->channel);
  }
  if (strip->encoder) rmt_del_encoder(strip->encoder);
  if (strip->frame) heap_caps_free(strip->frame);
  if (strip->gpio >= 0) {
    // Held low, a strip without a signal stays dark.
    const gpio_num_t pin = static_cast<gpio_num_t>(strip->gpio);
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
  }
  delete strip;
}

}  // namespace

int8_t open(int8_t gpio, Model model, uint16_t count, uint16_t supply_ma) {
  int8_t slot = kNoSlot;
  for (uint8_t i = 0; i < kMaxStrips && slot < 0; ++i) {
    if (!g_strips[i]) slot = static_cast<int8_t>(i);
  }
  if (slot < 0 || gpio < 0 || count == 0 || count > kMaxLeds || model >= Model::Count || !ensure_task()) {
    return kNoSlot;
  }
  Strip* strip = new (std::nothrow) Strip();
  if (!strip) return kNoSlot;
  strip->model = model;
  strip->count = count;
  strip->supply_ma = supply_ma;
  strip->bytes = static_cast<uint32_t>(count) * bytesPerLed(model);
  // The encoder reads the frame from the sender's interrupt: internal RAM.
  strip->frame = static_cast<uint8_t*>(heap_caps_calloc(1, strip->bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

  rmt_tx_channel_config_t tx{};
  tx.gpio_num = static_cast<gpio_num_t>(gpio);
  tx.clk_src = RMT_CLK_SRC_DEFAULT;
  tx.resolution_hz = kResolutionHz;
  tx.trans_queue_depth = 1;
  // With DMA a frame needs no interrupt on its way: a short strip fits in
  // the buffer at once, a long one is refilled every 0.6 ms.
  const uint32_t symbols = strip->bytes * 8 + 2;
  tx.mem_block_symbols = symbols < 64 ? 64 : symbols > 1024 ? 1024 : (symbols + 1) & ~1U;
  tx.flags.with_dma = 1;
  bool ok = strip->frame != nullptr;
  if (ok && rmt_new_tx_channel(&tx, &strip->channel) != ESP_OK) {
    // The chip's only DMA sender is taken: three blocks of its own memory.
    tx.flags.with_dma = 0;
    tx.mem_block_symbols = 144;
    ok = rmt_new_tx_channel(&tx, &strip->channel) == ESP_OK;
  }
  rmt_bytes_encoder_config_t bits{};
  bits.bit0 = {3, 1, 9, 0};  // duration0, level0, duration1, level1
  bits.bit1 = {6, 1, 6, 0};
  bits.flags.msb_first = 1;
  ok = ok && rmt_new_bytes_encoder(&bits, &strip->encoder) == ESP_OK && rmt_enable(strip->channel) == ESP_OK;
  if (!ok) {
    destroy(strip);
    return kNoSlot;
  }
  strip->gpio = gpio;
  strip->last_ms = millis();
  xSemaphoreTake(g_lock, portMAX_DELAY);
  g_strips[slot] = strip;
  xSemaphoreGive(g_lock);
  xTaskNotifyGive(g_task);
  return slot;
}

void close(int8_t slot) {
  Strip* strip = strip_at(slot);
  if (!strip) return;
  xSemaphoreTake(g_lock, portMAX_DELAY);
  g_strips[slot] = nullptr;
  xSemaphoreGive(g_lock);
  rmt_tx_wait_all_done(strip->channel, kSendMs);
  memset(strip->frame, 0, strip->bytes);
  send(*strip);
  rmt_tx_wait_all_done(strip->channel, kSendMs);
  destroy(strip);
}

void set(int8_t slot, const Light& light) {
  Strip* strip = strip_at(slot);
  if (!strip) return;
  portENTER_CRITICAL(&g_mux);
  strip->target = light;
  strip->changed = true;
  portEXIT_CRITICAL(&g_mux);
  xTaskNotifyGive(g_task);
}

}  // namespace led_strip

#include "src/io/dht_reader.h"

#include <Arduino.h>
#include <atomic>
#include <driver/gpio.h>
#include <driver/rmt_rx.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <new>

namespace dht_reader {
namespace {

// The answer is 43 symbols; the receiver's own memory holds 48.
constexpr size_t kSymbols = 64;
// The request holds the line low this long; the DHT11 needs 18 ms.
constexpr uint32_t kRequestUsDht22 = 1100;
constexpr uint32_t kRequestUsDht11 = 20000;
// Request and answer are over after this; else the sensor is not there.
constexpr uint32_t kAnswerMs = 60;

enum State : uint8_t { kIdle, kRequesting, kListening, kReceived, kFailed };

struct Sensor {
  int8_t gpio = -1;
  bool dht11 = false;
  rmt_channel_handle_t channel = nullptr;
  esp_timer_handle_t release = nullptr;
  std::atomic<uint8_t> state{kIdle};
  size_t received = 0;
  uint32_t started_ms = 0;
  rmt_symbol_word_t symbols[kSymbols] = {};
};

Sensor* g_sensors[kMaxSensors] = {};

Sensor* sensor_at(int8_t slot) {
  return slot >= 0 && slot < kMaxSensors ? g_sensors[slot] : nullptr;
}

bool on_received(rmt_channel_handle_t, const rmt_rx_done_event_data_t* data, void* arg) {
  Sensor* sensor = static_cast<Sensor*>(arg);
  sensor->received = data->num_symbols;
  sensor->state.store(kReceived);
  return false;
}

// Ends the request: the receiver listens, then the line is let go and the
// sensor answers. Runs in the timer task.
void release(void* arg) {
  Sensor* sensor = static_cast<Sensor*>(arg);
  rmt_receive_config_t config{};
  config.signal_range_min_ns = 2000;    // Shorter pulses are noise.
  config.signal_range_max_ns = 500000;  // High this long: the answer is over.
  const bool listening =
      rmt_receive(sensor->channel, sensor->symbols, sizeof(sensor->symbols), &config) == ESP_OK;
  sensor->state.store(listening ? kListening : kFailed);
  gpio_set_level(static_cast<gpio_num_t>(sensor->gpio), 1);
}

void destroy(Sensor* sensor) {
  if (sensor->release) esp_timer_delete(sensor->release);
  if (sensor->channel) {
    rmt_disable(sensor->channel);
    rmt_del_channel(sensor->channel);
  }
  if (sensor->gpio >= 0) {
    const gpio_num_t pin = static_cast<gpio_num_t>(sensor->gpio);
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin, GPIO_FLOATING);
  }
  sensor->~Sensor();
  heap_caps_free(sensor);
}

}  // namespace

int8_t open(int8_t gpio, bool dht11) {
  int8_t slot = kNoSlot;
  for (uint8_t i = 0; i < kMaxSensors && slot < 0; ++i) {
    if (!g_sensors[i]) slot = static_cast<int8_t>(i);
  }
  if (slot < 0 || gpio < 0) return kNoSlot;
  // The receiver writes into it from its interrupt: internal RAM.
  void* memory = heap_caps_calloc(1, sizeof(Sensor), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!memory) return kNoSlot;
  Sensor* sensor = new (memory) Sensor();
  sensor->dht11 = dht11;

  rmt_rx_channel_config_t rx{};
  rx.gpio_num = static_cast<gpio_num_t>(gpio);
  rx.clk_src = RMT_CLK_SRC_DEFAULT;
  rx.resolution_hz = 1000000;  // Microseconds.
  rx.mem_block_symbols = 48;
  rmt_rx_event_callbacks_t callbacks{};
  callbacks.on_recv_done = on_received;
  esp_timer_create_args_t timer{};
  timer.callback = release;
  timer.arg = sensor;
  timer.name = "dht";
  bool ok = rmt_new_rx_channel(&rx, &sensor->channel) == ESP_OK;
  ok = ok && rmt_rx_register_event_callbacks(sensor->channel, &callbacks, sensor) == ESP_OK &&
       rmt_enable(sensor->channel) == ESP_OK && esp_timer_create(&timer, &sensor->release) == ESP_OK;
  if (!ok) {
    destroy(sensor);
    return kNoSlot;
  }
  // Open drain with the pull-up: high at rest, low only while it asks. The
  // receiver keeps listening to the pin.
  const gpio_num_t pin = static_cast<gpio_num_t>(gpio);
  sensor->gpio = gpio;
  gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
  gpio_set_level(pin, 1);
  gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD);
  g_sensors[slot] = sensor;
  return slot;
}

void close(int8_t slot) {
  Sensor* sensor = sensor_at(slot);
  if (!sensor) return;
  g_sensors[slot] = nullptr;
  // A release that already runs must end before the sensor goes.
  if (esp_timer_stop(sensor->release) != ESP_OK) {
    for (uint8_t i = 0; i < 20 && sensor->state.load() == kRequesting; ++i) delay(1);
  }
  destroy(sensor);
}

bool start(int8_t slot) {
  Sensor* sensor = sensor_at(slot);
  if (!sensor) return false;
  const uint8_t state = sensor->state.load();
  if (state == kRequesting || state == kListening) return false;
  sensor->state.store(kRequesting);
  sensor->started_ms = millis();
  gpio_set_level(static_cast<gpio_num_t>(sensor->gpio), 0);
  if (esp_timer_start_once(sensor->release, sensor->dht11 ? kRequestUsDht11 : kRequestUsDht22) != ESP_OK) {
    gpio_set_level(static_cast<gpio_num_t>(sensor->gpio), 1);
    sensor->state.store(kIdle);
    return false;
  }
  return true;
}

Result take(int8_t slot, dht_frame::Values& out) {
  Sensor* sensor = sensor_at(slot);
  if (!sensor) return Result::Failed;
  const uint8_t state = sensor->state.load();
  if (state == kRequesting || state == kListening) {
    if (millis() - sensor->started_ms < kAnswerMs) return Result::Busy;
    // No answer: a sensor that is not there, or a line held low.
    if (state == kRequesting && esp_timer_stop(sensor->release) != ESP_OK) return Result::Busy;
    rmt_disable(sensor->channel);
    rmt_enable(sensor->channel);
    gpio_set_level(static_cast<gpio_num_t>(sensor->gpio), 1);
    sensor->state.store(kIdle);
    return Result::Failed;
  }
  sensor->state.store(kIdle);
  if (state != kReceived) return Result::Failed;
  // The lengths of the line's high phases, in their order.
  uint16_t highs[kSymbols * 2];
  size_t count = 0;
  for (size_t i = 0; i < sensor->received && i < kSymbols; ++i) {
    const rmt_symbol_word_t& symbol = sensor->symbols[i];
    if (symbol.level0 && symbol.duration0) highs[count++] = symbol.duration0;
    if (symbol.level1 && symbol.duration1) highs[count++] = symbol.duration1;
  }
  return dht_frame::decode(highs, count, sensor->dht11, out) ? Result::Done : Result::Failed;
}

}  // namespace dht_reader

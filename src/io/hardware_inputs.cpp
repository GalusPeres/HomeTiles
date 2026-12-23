#include "src/io/hardware_inputs.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/pulse_cnt.h>
#include <esp_timer.h>
#include <new>

namespace hardware_inputs {
namespace {

using input_gestures::Button;
using input_gestures::Debounce;
using input_gestures::Encoder;
using Gesture = input_gestures::Event;

// Turns are reported in portions: a fast turn would otherwise send an event
// for every click.
constexpr uint32_t kTurnEventMs = 80;
// The counter starts over at its limits; it is cleared long before.
constexpr int kCounterLimit = 30000;
constexpr int kCounterClear = 10000;
// Shorter pulses on the encoder's pins are no edges. Longer bounce counts
// forth and back and cancels itself out.
constexpr uint32_t kGlitchNs = 1000;

struct Edge {
  uint32_t ms;
  bool pressed;
};

// A contact as the timer reads it. Its edges wait in a small ring for the
// loop; 8 are four presses.
struct Contact {
  int8_t gpio = -1;
  bool to_ground = true;
  Debounce debounce;
  Edge edges[8] = {};
  uint8_t head = 0;
  uint8_t count = 0;
};

struct Slot {
  Contact contact;
  Button button;
  pcnt_unit_handle_t unit = nullptr;
  pcnt_channel_handle_t channel_a = nullptr;
  pcnt_channel_handle_t channel_b = nullptr;
  int8_t gpio_a = -1;
  int8_t gpio_b = -1;
  bool reversed = false;
  uint8_t counts_per_click = 4;
  int last_count = 0;
  Encoder encoder;
  int32_t turned = 0;
  uint32_t turn_event_ms = 0;
};

// Only what is connected takes memory. The loop task opens and closes the
// slots, the timer task reads their contacts.
Slot* g_slots[kMaxSlots] = {};
// Guards the slots' contacts between the two.
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
esp_timer_handle_t g_timer = nullptr;
bool g_timer_running = false;

bool read_pressed(const Contact& contact) {
  const int level = gpio_get_level(static_cast<gpio_num_t>(contact.gpio));
  return contact.to_ground ? level == 0 : level != 0;
}

void sample_contacts(void*) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&g_mux);
  for (Slot* slot : g_slots) {
    if (!slot || slot->contact.gpio < 0) continue;
    Contact& contact = slot->contact;
    if (!contact.debounce.sample(read_pressed(contact))) continue;
    constexpr uint8_t kRing = sizeof(contact.edges) / sizeof(contact.edges[0]);
    if (contact.count == kRing) continue;  // The loop stood still for four presses.
    contact.edges[(contact.head + contact.count) % kRing] = {now, contact.debounce.pressed()};
    ++contact.count;
  }
  portEXIT_CRITICAL(&g_mux);
}

bool take_edge(Contact& contact, Edge& out) {
  bool taken = false;
  portENTER_CRITICAL(&g_mux);
  if (contact.count) {
    out = contact.edges[contact.head];
    contact.head = static_cast<uint8_t>((contact.head + 1) % (sizeof(contact.edges) / sizeof(contact.edges[0])));
    --contact.count;
    taken = true;
  }
  portEXIT_CRITICAL(&g_mux);
  return taken;
}

// The timer runs only while there is a contact to read.
void update_timer() {
  bool wanted = false;
  for (const Slot* slot : g_slots) wanted = wanted || (slot && slot->contact.gpio >= 0);
  if (wanted == g_timer_running) return;
  if (!wanted) {
    esp_timer_stop(g_timer);
    g_timer_running = false;
    return;
  }
  if (!g_timer) {
    esp_timer_create_args_t args{};
    args.callback = sample_contacts;
    args.name = "io_contacts";
    args.skip_unhandled_events = true;
    if (esp_timer_create(&args, &g_timer) != ESP_OK) {
      Serial.println("[HardwareIO] Contact timer could not be created");
      return;
    }
  }
  g_timer_running = esp_timer_start_periodic(g_timer, input_gestures::kSampleMs * 1000ULL) == ESP_OK;
  if (!g_timer_running) Serial.println("[HardwareIO] Contact timer could not be started");
}

void configure_input(int8_t gpio, bool pull_up) {
  gpio_config_t config{};
  config.pin_bit_mask = 1ULL << gpio;
  config.mode = GPIO_MODE_INPUT;
  config.pull_up_en = pull_up ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
  config.pull_down_en = pull_up ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE;
  config.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&config);
}

void release_pin(int8_t gpio) {
  if (gpio < 0) return;
  const gpio_num_t pin = static_cast<gpio_num_t>(gpio);
  gpio_set_direction(pin, GPIO_MODE_INPUT);
  gpio_set_pull_mode(pin, GPIO_FLOATING);
}

void open_contact(Contact& contact, int8_t gpio, bool to_ground) {
  configure_input(gpio, to_ground);
  // The pull resistor needs a moment; a button held right now is no press.
  delayMicroseconds(50);
  contact.gpio = gpio;
  contact.to_ground = to_ground;
  contact.debounce.reset(read_pressed(contact));
}

Slot* slot_at(int8_t index) {
  return index >= 0 && index < kMaxSlots ? g_slots[index] : nullptr;
}

int8_t free_slot() {
  for (uint8_t i = 0; i < kMaxSlots; ++i) {
    if (!g_slots[i]) return static_cast<int8_t>(i);
  }
  return kNoSlot;
}

// Hands a finished slot to the timer task, or takes it back.
void set_slot(int8_t index, Slot* slot) {
  portENTER_CRITICAL(&g_mux);
  g_slots[index] = slot;
  portEXIT_CRITICAL(&g_mux);
  update_timer();
}

void delete_counter(Slot& slot) {
  if (slot.unit) {
    pcnt_unit_stop(slot.unit);
    pcnt_unit_disable(slot.unit);
  }
  if (slot.channel_a) pcnt_del_channel(slot.channel_a);
  if (slot.channel_b) pcnt_del_channel(slot.channel_b);
  if (slot.unit) pcnt_del_unit(slot.unit);
  slot.unit = nullptr;
  slot.channel_a = nullptr;
  slot.channel_b = nullptr;
}

// Both pins' edges count, each up or down by the other pin's level: four
// counts per full cycle, positive to the right on the common KY-040 and EC11.
bool create_counter(Slot& slot) {
  pcnt_unit_config_t unit{};
  unit.clk_src = PCNT_CLK_SRC_DEFAULT;
  unit.low_limit = -kCounterLimit;
  unit.high_limit = kCounterLimit;
  if (pcnt_new_unit(&unit, &slot.unit) != ESP_OK) {
    slot.unit = nullptr;
    return false;
  }
  pcnt_glitch_filter_config_t filter{};
  filter.max_glitch_ns = kGlitchNs;
  pcnt_chan_config_t a{};
  a.edge_gpio_num = slot.gpio_a;
  a.level_gpio_num = slot.gpio_b;
  pcnt_chan_config_t b{};
  b.edge_gpio_num = slot.gpio_b;
  b.level_gpio_num = slot.gpio_a;
  const bool ok =
      pcnt_unit_set_glitch_filter(slot.unit, &filter) == ESP_OK &&
      pcnt_new_channel(slot.unit, &a, &slot.channel_a) == ESP_OK &&
      pcnt_new_channel(slot.unit, &b, &slot.channel_b) == ESP_OK &&
      pcnt_channel_set_edge_action(slot.channel_a, PCNT_CHANNEL_EDGE_ACTION_DECREASE,
                                   PCNT_CHANNEL_EDGE_ACTION_INCREASE) == ESP_OK &&
      pcnt_channel_set_level_action(slot.channel_a, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                    PCNT_CHANNEL_LEVEL_ACTION_INVERSE) == ESP_OK &&
      pcnt_channel_set_edge_action(slot.channel_b, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                   PCNT_CHANNEL_EDGE_ACTION_DECREASE) == ESP_OK &&
      pcnt_channel_set_level_action(slot.channel_b, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                    PCNT_CHANNEL_LEVEL_ACTION_INVERSE) == ESP_OK;
  // The encoder's contacts close to ground; a module's own resistors add to
  // the chip's.
  gpio_set_pull_mode(static_cast<gpio_num_t>(slot.gpio_a), GPIO_PULLUP_ONLY);
  gpio_set_pull_mode(static_cast<gpio_num_t>(slot.gpio_b), GPIO_PULLUP_ONLY);
  delayMicroseconds(50);
  return ok && pcnt_unit_enable(slot.unit) == ESP_OK && pcnt_unit_clear_count(slot.unit) == ESP_OK &&
         pcnt_unit_start(slot.unit) == ESP_OK;
}

}  // namespace

int8_t openButton(int8_t gpio, bool to_ground) {
  const int8_t index = free_slot();
  if (index < 0 || gpio < 0) return kNoSlot;
  Slot* slot = new (std::nothrow) Slot();
  if (!slot) return kNoSlot;
  open_contact(slot->contact, gpio, to_ground);
  set_slot(index, slot);
  return index;
}

int8_t openEncoder(int8_t gpio_a, int8_t gpio_b, int8_t gpio_key) {
  const int8_t index = free_slot();
  if (index < 0 || gpio_a < 0 || gpio_b < 0) return kNoSlot;
  Slot* slot = new (std::nothrow) Slot();
  if (!slot) return kNoSlot;
  slot->gpio_a = gpio_a;
  slot->gpio_b = gpio_b;
  if (!create_counter(*slot)) {
    delete_counter(*slot);
    release_pin(gpio_a);
    release_pin(gpio_b);
    delete slot;
    return kNoSlot;
  }
  if (gpio_key >= 0) open_contact(slot->contact, gpio_key, true);
  set_slot(index, slot);
  return index;
}

void setEncoder(int8_t index, bool reversed, uint8_t counts_per_click) {
  Slot* slot = slot_at(index);
  if (!slot) return;
  slot->reversed = reversed;
  slot->counts_per_click = counts_per_click;
}

void close(int8_t index) {
  Slot* slot = slot_at(index);
  if (!slot) return;
  set_slot(index, nullptr);
  delete_counter(*slot);
  release_pin(slot->contact.gpio);
  release_pin(slot->gpio_a);
  release_pin(slot->gpio_b);
  delete slot;
}

bool next(int8_t index, uint32_t now_ms, Event& out) {
  Slot* open = slot_at(index);
  if (!open) return false;
  Slot& slot = *open;
  if (slot.contact.gpio >= 0) {
    Edge edge;
    while (take_edge(slot.contact, edge)) slot.button.edge(edge.pressed, edge.ms);
    const Gesture gesture = slot.button.next(now_ms);
    if (gesture != Gesture::None) {
      out = Event{gesture, 0};
      return true;
    }
  }
  int count = 0;
  if (!slot.unit || pcnt_unit_get_count(slot.unit, &count) != ESP_OK) return false;
  slot.turned += slot.encoder.add(count - slot.last_count, slot.counts_per_click, now_ms);
  slot.last_count = count;
  if (count > kCounterClear || count < -kCounterClear) {
    pcnt_unit_clear_count(slot.unit);
    slot.last_count = 0;
  }
  // Unsigned: an encoder nobody turned for weeks still answers.
  if (!slot.turned || now_ms - slot.turn_event_ms < kTurnEventMs) return false;
  const int32_t clicks = slot.reversed ? -slot.turned : slot.turned;
  out.type = clicks > 0 ? Gesture::TurnRight : Gesture::TurnLeft;
  out.steps = static_cast<uint16_t>(clicks > 0 ? clicks : -clicks);
  slot.turned = 0;
  slot.turn_event_ms = now_ms;
  return true;
}

}  // namespace hardware_inputs

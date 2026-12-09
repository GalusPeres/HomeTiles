#pragma once

#include <stddef.h>
#include <stdint.h>

#include "src/ui/status/panel_message_contract.h"

// The panel's messages from Home Assistant (panel_message_contract.h): the
// list the Bridge sent last, kept in RAM. The status card shows them
// (status_menu.h), the head a pill for each unseen one (head_stack.h). Loop task
// only, except isCommandTopic().
namespace panel_messages {

// {base}/cmnd/messages for the subscription list.
const char* commandTopic();
// True when topic is {base}/cmnd/messages. Safe on the MQTT worker.
bool isCommandTopic(const char* topic);
// Handles {base}/cmnd/messages. Returns true when the topic was it.
bool handleMqttMessage(const char* topic, const uint8_t* payload, size_t length);
// A list whose origin was already checked: the plain topic or a Bridge
// message on the encrypted command channel.
void handleCommandPayload(const uint8_t* payload, size_t length);

// Counts every change of the list.
uint32_t generation();
uint8_t count();
// The message at `index` (newest first) with its age as of now.
bool at(uint8_t index, panel_message::Message* out);
// Seen on the status card (RAM only): the head's stack leaves those out.
// markAllSeen() counts as a change of the list.
bool seen(uint8_t index);
uint8_t unseenCount();
void markAllSeen();
// The message that arrived since the last call, once.
bool takeNew(panel_message::Message* out);
// Takes a message off the list at once and tells the Bridge.
void dismiss(const char* id);
// Takes every message off and tells the Bridge.
void clearAll();
// The Web Admin's test message: the panel's own, shown like any other until
// it is dismissed.
// `icon`: an MDI name or empty for the bell; `fill` only with a color.
void showTest(const char* text, const char* icon = nullptr, bool has_color = false, uint32_t color = 0,
              bool fill = false, bool quiet = false);

}  // namespace panel_messages

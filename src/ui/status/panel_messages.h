#pragma once

#include <stddef.h>
#include <stdint.h>

#include "src/ui/status/panel_message_contract.h"

// The panel's messages from Home Assistant (panel_message_contract.h): the
// list the Bridge sent last, kept in RAM. The status card shows them
// (status_menu.h), the head a bell with their count (message_ui.h). Loop task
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
// The message that arrived since the last call, once.
bool takeNew(panel_message::Message* out);
// Takes a message off the list at once and tells the Bridge.
void dismiss(const char* id);

}  // namespace panel_messages

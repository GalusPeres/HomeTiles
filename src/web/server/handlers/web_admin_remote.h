#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

class WebAdminServer;

// The Web Admin's requests from Home Assistant, over the direct link: read
// and change pages and tiles, take a screenshot (Bridge dashboard_link.py).
//
// - {base}/cmnd/dashboard: {"v":1,"id":"<16 hex>","m":"GET","p":"/api/tiles","q":"folder=0"}
//   with "t":"index=0&...\nindex=1&..." for several tiles of a page with one save
// - {base}/stat/dashboard/<id>: "<status> <content type>\n" and the answer
//
// Only what the table in web_admin_remote.cpp lists, never passwords, the
// network, files or updates; changes only with the Web Admin's switch
// (DeviceConfig::ha_setup, off from the start). Only over the direct link,
// whose session keys prove Home Assistant: from an MQTT broker it is ignored.
namespace web_admin_remote {

const char* commandTopic();
// Loop task. True: the topic is this one's (the request waits for service()).
bool handleMqttMessage(const char* topic, const uint8_t* payload, size_t length);
// The forms of the tiles that came with the request running now, a line each.
const String& tileForms();
// What a change took; test builds tell it with GET /api/dashboard.
void noteTimes(const char* what);
// One request or one step of its answer; from WebAdminServer::handle(), awake
// and asleep.
void service(WebAdminServer& admin);

}  // namespace web_admin_remote

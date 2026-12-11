// The screensaver from Home Assistant (#176, user 2026-12-11, mockup
// build/design-mockups/screensaver-ha): the Bridge's Screensaver switch sends
// ON (show it now) or OFF (end it and show Home); its state is the View
// state's mode. The View select lists "screensaver" beside Home for a Bridge
// of level 9 (an older Bridge drops a catalog page with an unknown id). The
// screensaver's and Back to Home's times take sleep_mains' steps both ways,
// and a change in the panel's own settings reaches Home Assistant.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';

const topics = readRepoFile('src/network/mqtt/mqtt_topics.cpp');
for (const [key, domain, leaf] of [['SCREENSAVER_CMND', 'Command', 'screensaver'],
  ['SCREENSAVER_AFTER_CMND', 'Command', 'screensaver_after'], ['SCREENSAVER_AFTER_STAT', 'State', 'screensaver_after'],
  ['HOME_AFTER_CMND', 'Command', 'home_after'], ['HOME_AFTER_STAT', 'State', 'home_after']]) {
  assert.match(topics, new RegExp(`\\{TopicKey::${key}, TopicDomain::${domain}, "${leaf}"\\}`), key);
}

const handlers = readRepoFile('src/network/mqtt/mqtt_handlers.cpp');
for (const [key, handler] of [['SCREENSAVER_CMND', 'handleScreensaverCommand'],
  ['SCREENSAVER_AFTER_CMND', 'handleScreensaverAfterCommand'], ['HOME_AFTER_CMND', 'handleHomeAfterCommand']]) {
  assert.match(handlers, new RegExp(`\\{TopicKey::${key}, ${handler}, false\\}`), `${key} is routed and subscribed`);
}
assert.match(handlers, /static void handleScreensaverCommand\(const char\* payload, size_t\) \{\s*bool on = false;\s*if \(!parseBoolPayload\(payload, &on\)\) return;\s*viewNavigationScreensaver\(on\);/);
assert.match(handlers, /static void handleScreensaverAfterCommand[\s\S]*?if \(!parseSleepPayload\(payload, &enabled, &seconds\)\) return;[\s\S]*?configManager\.saveScreensaverTimeout\(enabled, enabled \? seconds : cfg\.auto_screensaver_seconds\);\s*mqttPublishDeviceSettings\(\);/);
assert.match(handlers, /static void handleHomeAfterCommand[\s\S]*?if \(!parseSleepPayload\(payload, &enabled, &seconds\)\) return;[\s\S]*?configManager\.saveHomeReturn\(enabled, enabled \? seconds : cfg\.home_return_seconds\);\s*mqttPublishDeviceSettings\(\);/);
assert.match(handlers, /publish_state\(TopicKey::SCREENSAVER_AFTER_STAT,\s*sleepLabelFromConfig\(cfg\.auto_screensaver_enabled, cfg\.auto_screensaver_seconds\)\);/);
assert.match(handlers, /publish_state\(TopicKey::HOME_AFTER_STAT,\s*sleepLabelFromConfig\(cfg\.home_return_enabled, cfg\.home_return_seconds\)\);/);

// The panel's own settings reach Home Assistant too.
const settings = readRepoFile('src/ui/tabs/settings/tab_settings.cpp');
assert.match(settings, /configManager\.saveHomeReturn\([^;]*\);\s*\/\/[^\n]*\n\s*mqttPublishDeviceSettings\(\);/);
assert.match(settings, /configManager\.saveScreensaverTimeout\([^;]*;\s*\/\/[^\n]*\n\s*mqttPublishDeviceSettings\(\);/);

// The Bridge creates the switch and the selects for a panel that announces it.
assert.match(readRepoFile('src/network/bridge/ha_bridge_config.cpp'), /json \+= ",\\"screensaver_control\\":true";/);
assert.match(readRepoFile('src/network/bridge/ha_bridge_config.h'),
  /bool supportsViewScreensaver\(\) const \{ return entity_search_ >= 9; \}/);

const navigation = readRepoFile('src/ui/navigation/view_navigation.cpp');
assert.match(navigation, /bool screensaverTarget\(\) \{ return haBridgeConfig\.supportsViewScreensaver\(\); \}/);
// Beside Home, only for a Bridge that knows it; English like Home's name.
assert.match(navigation, /if \(folder == TileConfig::rootFolderId\(\) && screensaverTarget\(\)\) \{\s*JsonObject saver = options\.createNestedObject\(\);\s*saver\["id"\] = "screensaver";\s*saver\["label"\] = "Screensaver";/);
assert.match(navigation, /if \(requested == "screensaver" && screensaverTarget\(\)\) \{\s*showScreensaverNow\(\);\s*return true;/);
assert.match(navigation, /void showScreensaverNow\(\) \{\s*cancelPending\(\);\s*auto_close\.active = false;\s*powerManager\.wakeFromDisplaySleep\("screensaver command"\);\s*show_image_screensaver\(\);/);
// Off ends a shown screensaver and shows Home, like Back to Home.
const off = navigation.slice(navigation.indexOf('void viewNavigationScreensaver(bool on) {'));
assert.match(off, /if \(!is_image_screensaver_visible\(\)\) return;[\s\S]*?hide_image_screensaver\(\);\s*viewNavigationClosePopups\(\);\s*hide_pin_popup\(\);\s*uiManager\.switchToFolder\(TileConfig::rootFolderId\(\)\);/);

console.log('Screensaver from Home Assistant (#176): switch command, View target for level 9, both times both ways: PASS');

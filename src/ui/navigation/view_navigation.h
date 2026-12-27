#pragma once

#include <Arduino.h>
#include <lvgl.h>

// Main-loop only, like the existing folder and popup services.
void viewNavigationConnected();
void viewNavigationService();
bool viewNavigationHandleMessage(const char* topic, const char* payload, size_t length);
void viewNavigationSource(lv_obj_t* source);
void viewNavigationPopupShown(lv_obj_t* overlay, const char* entity);
void viewNavigationClosePopups();
// Opens a view like the View select does, from the panel itself (a
// notification rule, message_settings.cpp): `target` is "home",
// "folder:<id>", "tile:<id>" or "full:<id>". With `close_s` the view goes
// again after that long without a touch and the folder before it comes back.
// False while the catalog is not ready or has no such target.
bool viewNavigationOpenTarget(const char* target, uint16_t close_s);
// The page shows, nothing over it, and no change of page is under way.
bool viewNavigationPageShown(uint16_t folder);
// One step on the way there; asked again until it shows (web_admin_remote.cpp).
void viewNavigationBringPage(uint16_t folder);
// A tile's popup shows (the camera's full screen counts).
bool viewNavigationPopupOpen();
// Every target with its name, pages first, then the popups, then the
// cameras' full screens (`full`), for the Web Admin's rule editor.
bool viewNavigationTargetsReady();
void viewNavigationForEachTarget(void (*visit)(const char* id, const char* label, bool full, void* context),
                                 void* context);
// Back to Home after the configured time without a touch (#163); main loop,
// awake and asleep, with the display's last activity.
void viewNavigationServiceHomeReturn(uint32_t last_activity_ms);
// An open popup closes after the configured time without a touch; the page
// under it stays.
void viewNavigationServicePopupClose(uint32_t last_activity_ms);
// The screensaver from Home Assistant (#176): on shows it now, off ends a
// shown one and shows Home.
void viewNavigationScreensaver(bool on);
// A popup reads its tile's colors and options once, when it opens. A grid
// reload (a Web Admin save) replaces the tiles, so the reload asks for the
// tile of the visible popup first and reopens that popup from the new tile
// afterwards, like a local tap; the popup then shows the tile's new colors.
uint16_t viewNavigationVisiblePopupTile();
void viewNavigationReopenPopup(uint16_t view_id);

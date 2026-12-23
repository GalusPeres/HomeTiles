#pragma once

#include <lvgl.h>
#include "src/ui/shared/ui_theme.h"

struct PopupShellParts {
  lv_obj_t* overlay;
  lv_obj_t* card;
  lv_obj_t* title;
  lv_obj_t* icon;
  lv_obj_t* close;
};

// Build a cached content owner with the standard Light geometry. Header
// objects retain each type's state; show_popup_shell presents the shared header.
PopupShellParts create_popup_body(lv_event_cb_t close_handler, void* context,
                                 uint32_t color = ui_theme::popup_card());

// The UI owns one visible frame/header. Type-specific resident cards supply
// only their cached content and keep their existing event/state ownership.
// `value` is an optional hidden label holding the entity's current value.
// While it has text, the header shows a smaller one-line title with the value
// below it; popups without a value keep the classic header.
void show_popup_shell(lv_obj_t* owner_overlay, lv_obj_t* body,
                      lv_obj_t* title, lv_obj_t* icon, lv_obj_t* close,
                     void (*dismiss)() = nullptr, lv_obj_t* value = nullptr);
void hide_popup_shell(lv_obj_t* body);
void sync_popup_shell();
// True from show_popup_shell() until the popup is hidden again. Every tile
// popup and the PIN pad open through the shell.
bool popup_shell_active();
// The screensaver tells while its overlay is on the top layer
// (image_screensaver.cpp): a popup opened meanwhile joins it there.
void popup_shell_screensaver_open(bool open);
// A popup opened over the screensaver (the shell on the top layer above
// its overlay, show_popup_shell); a page popup left open under it is not.
bool popup_shell_over_screensaver();
// Such a popup covers the area completely (its frame or an opaque block):
// nothing under it shows there.
bool popup_shell_covers_over_screensaver(const lv_area_t& area);
// The open popup's body (its card), nullptr without one.
lv_obj_t* popup_shell_body();
// The shell that holds the open popup (frame, header and body), nullptr
// without one; `obj` lies in the open popup.
lv_obj_t* popup_shell_root();
bool popup_shell_contains(lv_obj_t* obj);
// Closes the open popup the way its X does: the popup's own handler still
// owns command completion, PIN handling and cleanup, and may refuse or only
// go a step back (popup_shell_active() tells). False without an open popup
// or while its X is disabled.
bool popup_shell_request_close();
// Whether that X works now.
bool popup_shell_can_close();
// A swipe to Home pushes the screen with the open popup away (page_slide.h):
// the popup stays open while LVGL draws Home without it, until the finger let
// go. The caller draws the whole screen anew.
void popup_shell_out_of_sight(bool on);
// Sets the active popup body's background; the frame copies it on the next
// sync. Used when an open popup follows its tile's color.
void popup_shell_follow_tile_color(uint32_t color);
// The circle options of the tile that opens the next popup (Icon circle
// Off/Global/On and "Circle in icon color"), so the header disc looks like
// the tile's disc. The next show_popup_shell() takes them; popups opened
// without a tile keep the default disc (tinted by a colored icon, shown).
// `from_icon`: the popup shows the tile color and that is "From icon": the
// circle is computed for the popup's own card. `tile_tint`: the strength of
// the tile color "From icon" (0 = another tile color); every other popup
// computes the circle for the card that strength gives, so header circle and
// controls are exactly the tile's.
void popup_shell_use_tile_disc(bool off, bool follows_global, bool glow, bool from_icon = false,
                               uint8_t tile_tint = 0);
// A popup opened without a tile (Settings) drops options a tile click left
// behind without opening a popup, for example a folder without a PIN.
void popup_shell_use_no_tile_disc();
// While a control is dragged (the Light popup's color wheel and Kelvin
// slider), the close button keeps its press color: it only shows while the
// close button is pressed, and restyling it on every step drew one more area
// per frame. It takes the current color once the drag ends (false) and when
// the popup closes.
void popup_shell_hold_close_fill(bool hold);
// The fill of the controls around the header for a popup (card) and icon
// color, with the options of the tile that opens (or opened) the popup: the
// circle's color whenever the circle is tinted, else the neutral step
// (tone_color::fill), and its control opacity. The pressed close button, the
// footer controls (popup_nav_style.h), the editors, the PIN keys and the
// Light popup's track and buttons use it.
void popup_shell_control_fill(uint32_t card_rgb, uint32_t icon_rgb, lv_color_t& color, lv_opa_t& opa,
                              bool* tinted = nullptr);
// A control pressed on a control surface (a pressed PIN key, the date arrows
// on their field): one more control step (tone_color::Fill::raised_color).
void popup_shell_control_raised_fill(uint32_t card_rgb, uint32_t icon_rgb, lv_color_t& color, lv_opa_t& opa);
// The header disc's fill as shown now (color and opacity), for a popup's own
// parts in the circle's color (the Media popup's list scrollbar). False
// without a shown shell.
bool popup_shell_disc_fill(lv_color_t& color, lv_opa_t& opa);

// Home Assistant pulses the state icon while a command runs or the device
// needs attention (Lock, Alarm panel): the shared header icon, while the
// popup showing `body` is the active one. Another popup stops it.
void popup_shell_pulse_icon(lv_obj_t* body, bool on);

// A PIN-protected Folder or Settings: the shared header icon carries the lock
// of its tile (icon_lock_mark.h) while the popup showing `body` is the active
// one. Another popup removes it.
void popup_shell_icon_lock(lv_obj_t* body, bool on);

// The theme changed (UIManager::processThemeChange): hides the shown popup and
// deletes every popup body and the shell. Each popup's own delete handler
// frees its context; the preloads and the next opening build them again in
// the new colors.
void popup_shell_delete_popups();

// A popup that takes its tile's color shows it with the open surface
// (popup_surface::g_open_surface): its fixed texts and icons, colored when it
// was built, take that surface's roles (and back on the next opening).
void popup_follow_surface(lv_obj_t* root);
// The open surface changed while the popup shows (its tile got or lost its
// fill, a light switched in the Light popup): the shown body's fixed texts
// and icons take the new surface's roles.
void popup_follow_open_surface();
// An opener on a screen in another design than the last opener's (a
// screensaver tile in its own Dark or Light, tile_screen.h, or back on the
// panel's theme): every popup takes that design's roles now, before the
// opened one applies its content (recolored after it, a white value on a
// colored pill turned dark, b656). The opener calls it after setting the
// open surface (tile_icon_source).
void popup_follow_screen();
// The surface `root`'s content was last shown with (kThemeSurface before its
// first show): a hidden popup that refreshes draws with it, so the next show
// recolors it like the rest of its content.
int8_t popup_drawn_surface(lv_obj_t* root);

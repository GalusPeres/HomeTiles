#pragma once

#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>

// The head bar above the tiles (layouts, grid_layout.h): the Settings screen's
// head on Home and in every folder. A circle with the page's icon, its name,
// the time, and in a folder the way back under the name (a pill with the
// parent's name; a place has its way back on the left, only a card has an X:
// user 2026-12-08). Its right side opens the status card (status_menu.h),
// where Settings are. It replaces the Settings and Back tiles, which the
// shown grid then leaves out (shownTileLayout()).
namespace home_bar {

// The bar's places in screen pixels (the Settings head's): the Web Admin
// preview draws the same head from them (web_admin_styles.cpp).
struct Geometry {
  int disc;      // circle diameter
  int disc_x;    // circle left
  int center_y;  // the X's centre line
  int close;     // the X's (or gear's) box
  int close_x;   // its left
  int title_x;
  int title_w;
  int time_x;
  int time_w;
  int line;       // line height of the name's font (place_head::name_font)
  int time_line;  // line height of the time font
  // Home without the gear: the time's digits as far from the screen's right
  // edge as from its top, the title wider by as much.
  int time_x_alone;
  int title_w_alone;
};
Geometry geometry();
// The font of a card's one-line title in the head's place (the status
// card's): the popups' header title font.
const lv_font_t* head_font();
// The name of Home, a page or a folder as its head shows it (the way back
// names its parent with it; Settings the place it goes back to).
const char* place_name(uint16_t folder_id);
// The time's font, a size larger than the head font (user 2026-10-08).
const lv_font_t* time_font();
// HH:MM in the panel's time format; dashes until the clock is set.
void format_time(char* out, size_t size);
// Where the head's time starts: at the screen's right, on every level.
int time_x();
// A time label like the head's at x in `parent`, on the line `center_y`,
// kept current with the heads' (the status card draws the head's again).
lv_obj_t* create_time(lv_obj_t* parent, int x, int center_y);
// Home's title and icon in its head (the head bar tab, user 2026-10-13): its
// own, else `fallback` ("Home" in the panel's language) and the house.
const char* home_title(const char* fallback);
const char* home_icon();

// The page dots (user 2026-10-12, mockup build/design-mockups/pages): their
// size, the active one's width and the gap; the active one in the text
// color, the others light grey. The Web Admin preview draws the same.
struct DotSizes {
  int dot;
  int active;
  int gap;
};
DotSizes dot_sizes();
uint32_t dot_color(bool active);
// The color of the cards the head opens (status card, pages' overview) and of
// its press pills: halfway between the tile's card and the popups' (user
// 2026-12-10: the tile's was too dark, the popups' too light). The light
// theme's two are the same white.
uint32_t head_card();
// That card's frame line, halfway between the tiles' line and the popups'
// like its color (user 2026-12-10: the popups' line stayed on the darker
// card); the light theme keeps the popups' line. Follows "Tile borders".
void apply_head_card_frame(lv_obj_t* card);
// The row of `count` dots with `active` wide, at x, y in `parent`; the head
// and the pages' preview (page_preview.h) draw the same row.
int dots_width(int count);
lv_obj_t* create_dots(lv_obj_t* parent, int count, int active, int x, int y);

// The head's left side (user 2026-12-07, mockup
// build/design-mockups/notifications/interactive.html): the page's circle,
// its name beside it and, from two pages on, the dots under the name. The
// frame around it is the X's box around the circle: a press shows a pill of
// that height, and the pages' overview (page_preview.h) grows out of it with
// the same corner, its head drawing the same three parts in the same place.
struct NavPlaces {
  int frame;   // between the circle and the frame around it
  int dots_y;  // the dots' top in screen pixels
  // A folder's way back under its name (place_head.h): the pill's height
  // and top. A page's dots sit in the pill's band.
  int back_h;
  int back_y;
  // The name's baseline over the dots or the pill, the same for both.
  int name_base;
};
NavPlaces nav_places();
struct Nav {
  lv_obj_t* icon;   // the circle's icon label
  lv_obj_t* title;  // the name's label
  lv_obj_t* dots;   // the dot row, null without pages
  lv_obj_t* back;   // a folder's way back (the pill), null on Home and pages
  int right;        // the right end of the name, the dots and the pill in screen pixels
};
// The three parts for `folder_id` in `parent`, whose top left corner is at
// ox, oy on the screen; the name ends at `title_end` (screen pixels).
Nav create_nav(lv_obj_t* parent, uint16_t folder_id, int title_end, int ox, int oy);
// The circle one step from `base` instead of the head's base: on a card the
// head's circle would have the card's color and vanish.
void set_nav_base(const Nav& nav, uint32_t base);
// Another page's icon and name in the same parts (the overview's head when
// a swipe turns the page under it).
void set_nav_page(const Nav& nav, uint16_t folder_id);

// Builds the bar into a tile grid (one floating child at the screen's top,
// in the grid's top margin). Does nothing without the head bar layout.
// Home and its pages (tile_layouts::pages, user 2026-10-12) show the page
// dots under the name; a folder the way back there, its whole left side
// going back on a tap.
void build(lv_obj_t* grid, uint16_t folder_id);
// A swipe took over a press on the head's left side: its pill goes (it
// never hears the release then).
void cancel_press();
// The pages changed: the grid's bar again, with its new dots or way back.
void rebuild(lv_obj_t* grid, uint16_t folder_id);
// The folder's grid became visible: a page's line is at rest on its own dot,
// wherever it came from.
void shown(lv_obj_t* grid, uint16_t folder_id, uint16_t previous_folder_id);
// Any dot row's line (the pages' overview's own): from page `from` to `to`
// in `duration` ms, at rest on `to` without one.
void glide(lv_obj_t* dots, int from, int to, uint32_t duration);
// The head's left side that opens the pages' overview (its press is its
// own, home_bar.cpp).
bool is_dots(const lv_obj_t* obj);

// The built-in camera's red (camera_indicator.h): its stripe.
constexpr uint32_t kCameraRed = 0xC62828;
// The head's dots before the time and their rows on the status card: green
// while the built-in camera streams, Assist's blue while the microphone
// records (user 2026-12-12: the listening card is blue, so is its dot).
constexpr uint32_t kCameraDot = 0x22C55E;
constexpr uint32_t kMicDot = 0x4DA3FF;

// A screen row inside the head (the head bar layouts only): a swipe down
// from there pulls the pages' overview or the status card open
// (ui_manager.cpp).
bool in_head(int y);
// True for the bar's object among a grid's children: it is neither a tile
// nor an empty cell placeholder.
bool is_bar(const lv_obj_t* obj);
}  // namespace home_bar

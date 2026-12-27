#pragma once

#include <stdint.h>

// Where a new page comes from, on the screen as the user sees it. From the
// left or right it comes in beside the page that leaves. From below or above
// it lies still under that one, which is pushed off it like a sheet: Home
// (user 2026-12-23: moving up with it was the wrong effect there). A folder and
// Settings lie one level above the pages: swiped back they are pushed off to
// the side in the same way (user 2026-12-26: "wie ein Vorhang"; side by side is
// for the pages, which are neighbours).
enum class PageWay : uint8_t { FromRight, FromLeft, FromBelow, FromAbove, OffRight, OffLeft };

// Always inlined: a panel's interrupt asks them, also while a flash write has the
// cache off. The compiler had left one as a function in the flash (v0.9.14b8).
__attribute__((always_inline)) constexpr bool way_is_upright(PageWay way) { return way == PageWay::FromBelow || way == PageWay::FromAbove; }
// The new page lies still under the one that leaves.
__attribute__((always_inline)) constexpr bool way_uncovers(PageWay way) { return way != PageWay::FromRight && way != PageWay::FromLeft; }
// Sideways: the page that leaves goes to the left, else to the right.
__attribute__((always_inline)) constexpr bool way_goes_left(PageWay way) { return way == PageWay::FromRight || way == PageWay::OffLeft; }
// The same swipe on a place that lies over the pages.
constexpr PageWay way_off_the_pages(PageWay way) {
  return way == PageWay::FromRight ? PageWay::OffLeft : way == PageWay::FromLeft ? PageWay::OffRight : way;
}

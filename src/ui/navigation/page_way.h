#pragma once

#include <stdint.h>

// Where a new page comes from, on the screen as the user sees it. From the
// left or right it comes in beside the page that leaves. From below or above
// it lies still under that one, which is pushed off it like a sheet: Home
// (user 2026-12-23: moving up with it was the wrong effect there).
enum class PageWay : uint8_t { FromRight, FromLeft, FromBelow, FromAbove };

constexpr bool way_is_upright(PageWay way) { return way == PageWay::FromBelow || way == PageWay::FromAbove; }

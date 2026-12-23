#pragma once

#include <stdint.h>

// Where a new page comes from, on the screen as the user sees it.
enum class PageWay : uint8_t { FromRight, FromLeft, FromBelow, FromAbove };

constexpr bool way_is_upright(PageWay way) { return way == PageWay::FromBelow || way == PageWay::FromAbove; }

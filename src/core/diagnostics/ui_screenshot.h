#pragma once

#include "src/core/memory/psram_bytes.h"

// A picture of what the panel shows, as a JPEG in PSRAM. It needs no microSD
// card: until v0.9.13 the finished JPEG was written to the card only to be read
// back for the download, and a panel without a card had no screenshot at all.
namespace ui_screenshot {

// The loop's task only (it draws the page once more). False: `error` says why,
// in English.
bool take(PsramBytes& out, const char*& error);

}  // namespace ui_screenshot

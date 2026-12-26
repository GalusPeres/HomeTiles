#pragma once
// HomeTiles' camera popup fills the width of its card. On a screen larger than
// the boards' that is more than the Bridge sends (camera_stream.py: at most
// 752 x 424), so the frame keeps that size and stands in the card's middle.
#include "src/devices/device_select.h"
#include "src/ui/popups/media/media_popup_layout.h"
#include "src/ui/popups/popup_layout.h"

namespace popup_layout {
inline constexpr int kCameraContentWidth = kContentWidth < 760 ? kContentWidth : 760;
}
#define kContentWidth kCameraContentWidth
#include_next "src/video/camera_geometry.h"
#undef kContentWidth

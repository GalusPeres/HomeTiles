#pragma once

// The ESP32-S3's second core copies the drawn bands into the framebuffer.
// These panels have no engine for it: the UI's core copied every band itself
// and could not draw meanwhile, 33 of the 66 ms a full frame took (S3 b71
// FrameProbe). A task on core 0 has the band now, and the UI's core draws the
// next one into the other half of the draw memory (display_flush_gate.h,
// frame_list.h), as the P4 boards do with the PPA.
//
// Whoever needs the copy done and finds it not begun does it itself: a core 0
// that is busy with Wi-Fi never holds a frame up longer than the copy took
// before.
namespace rgb_band_copy {

// Once, before LVGL's draw unit gets its gate (DisplayManager::init()).
void offer();

}  // namespace rgb_band_copy

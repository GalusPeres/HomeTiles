#pragma once
// Stands in front of HomeTiles' own src/devices/device_select.h (include
// order, see CMakeLists.txt): this build has exactly one device, the Linux
// panel, in one of the shared layout classes.
//   HOMETILES_LINUX_WIDTH x HOMETILES_LINUX_HEIGHT come from the build.
#if !defined(HOMETILES_LINUX_WIDTH) || !defined(HOMETILES_LINUX_HEIGHT)
#define HOMETILES_LINUX_WIDTH 1280
#define HOMETILES_LINUX_HEIGHT 800
#endif
#ifndef DEVICE_LINUX
#define DEVICE_LINUX 1
#endif
// The same classes as the boards: up to 480 lines the small one, 1024x600 its
// own, everything else the large one (no macro).
#if HOMETILES_LINUX_HEIGHT <= 480 || HOMETILES_LINUX_WIDTH <= 480
#define DEVICE_LAYOUT_480X480
#elif HOMETILES_LINUX_HEIGHT <= 600
#define DEVICE_LAYOUT_1024X600
#endif

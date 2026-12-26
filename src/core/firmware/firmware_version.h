#pragma once

#include "version.txt"

// The release this source continues, also in a test build: the panel fetches
// its icon file from there.
inline constexpr char kHomeTilesReleaseTag[] = FW_VERSION;

// The name of the test builds: the coming release and a number that restarts
// at b1 for each release, like the Bridge betas. Count it up before every test
// build. System Update treats it as older than its release (version_order.h).
#define HOMETILES_BETA_VERSION "v0.9.13b6"

#if defined(DEVICE_GUITION_JC8012P4A1) && \
    defined(HOMETILES_ISSUE30_SAFE_BETA)
#undef FW_VERSION
#define FW_VERSION "v0.6.8b2"
#endif

// Every other test build: the local ones of the maintainer's boards (the beta
// defines) and every GitHub build that is not a release (HOMETILES_TEST_BUILD,
// firmware.yml).
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_CAMERA_BETA) || \
    defined(HOMETILES_TEST_BETA) || defined(HOMETILES_TEST_BUILD)
#undef FW_VERSION
#define FW_VERSION HOMETILES_BETA_VERSION
#endif

// The maintainer's own test builds get the developer tools, for example the
// internal storage in the Web Admin file manager. GitHub test builds do not.
#if defined(HOMETILES_ISSUE30_SAFE_BETA) || defined(HOMETILES_ISSUE38_BETA) || \
    defined(HOMETILES_CAMERA_BETA) || defined(HOMETILES_TEST_BETA)
#define HOMETILES_BETA_BUILD 1
#endif

// v0.9.13b5 and b6 only: the maintainer's P4 panels slide the way the ESP32-P4
// v3.x has to (p4_work_pages.h), so it can be seen here before it goes to an owner
// of one. All of them: each has a beta define of its own, b5 asked for one.
#if defined(HOMETILES_BETA_BUILD)
#define HOMETILES_SLIDE_WORK_PAGES 1
#endif

#ifndef FW_VERSION
#error "FW_VERSION is missing in version.txt"
#endif

#pragma once

// The port's speaker selection, in place of HomeTiles' (which maps each panel
// to its speaker board file). The Linux build has no speaker. The browser
// build has the web page's, wired like a codec-less I2S amplifier with a PDM
// microphone (src/devices/linux_panel/speaker_board.h, platform/web/
// i2s_web.cpp), so the sound settings, the timer sounds and the microphone
// switch work as on a panel. Its microphone hears silence, so there is no
// on-panel wake word: the model would only ever run on silence.

#include "src/devices/device_select.h"

#if defined(__EMSCRIPTEN__)
#define HOMETILES_SPEAKER_BOARD "src/devices/linux_panel/speaker_board.h"
#define HOMETILES_SPEAKER_PDM_MIC 1
// No control bus and no amplifier pin: speaker_board_web.cpp answers for both.
#define HOMETILES_CODEC_BUS_BY_BOARD 1
#define HOMETILES_SPEAKER_AMP_BY_BOARD 1
#define HOMETILES_SPEAKER 1
#endif

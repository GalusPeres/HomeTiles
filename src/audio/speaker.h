#pragma once

// Speaker playback for Home Assistant (Bridge media_player entity), on
// profiles with a speaker board file (HOMETILES_SPEAKER, speaker_select.h).
// On every other profile all functions are inexpensive stubs that report
// "not supported". MQTT contract: speaker_contract.h.
//
// The same worker also captures the board microphone for Home Assistant
// Assist (assist_contract.h), so one task owns I2S and both codecs: a capture
// session closes the speaker output first, and a play command ends capture.
// On wake word profiles (HOMETILES_WAKE_WORD) the worker also listens for the
// active wake words while nothing else uses I2S, runs the detection itself
// and hands the audio after a detection to the next Assist session.
//
// Threading:
//   - begin(), service(), onMqttConnected(), handleMqttMessage(),
//     handleCommandPayload(), handleAssistCommandPayload() and shutdown() run
//     on the Arduino loop task.
//   - isCommandTopic() and isAssistCommandTopic() may be called from the MQTT
//     worker.
//   - Codec access, the streaming download, decoding, the I2S output, the
//     microphone capture and the wake word inference run on a dedicated
//     worker task created by begin().

#include <Arduino.h>

namespace speaker {

// Exact-profile capability: true only where the speaker path is compiled.
bool supported();

// Loads the stored volume and starts the worker, which probes the codec.
// Needs the I2C bus from Device init.
void begin();

// Publishes retained status changes, re-announces the Bridge capability
// when the codec probe finished and stores volume changes once playback is
// idle. Runs in the awake and the sleep loop.
void service();

// Post-connect hook: the retained {base}/stat/audio and, once the mic
// answered, {base}/stat/assist status (with the wake word fields).
void onMqttConnected();

// Command topic for the explicit subscription list; nullptr when unsupported.
const char* commandTopic();
// True when topic is {base}/cmnd/audio. Safe on the MQTT worker.
bool isCommandTopic(const char* topic);
// {base}/cmnd/assist for the subscription list; nullptr when unsupported.
const char* assistCommandTopic();
// True when topic is {base}/cmnd/assist. Safe on the MQTT worker.
bool isAssistCommandTopic(const char* topic);
// Handles {base}/cmnd/audio and {base}/cmnd/assist. Returns true when the
// topic belonged to this module.
bool handleMqttMessage(const char* topic, const uint8_t* payload, size_t length);
// Processes a command whose origin was already checked: the plain topic or a
// Bridge message on the encrypted command channel.
void handleCommandPayload(const uint8_t* payload, size_t length);
// The same for Assist commands (data name "assist"). sealed is true for a
// Bridge message on the encrypted command channel.
void handleAssistCommandPayload(const uint8_t* payload, size_t length, bool sealed = false);

// Microphone switch, stored across restarts (off on a new panel). On, the
// panel listens for its chosen wake word; off, Assist sessions are refused
// and no wake word runs. Loop task only.
bool micEnabled();
void setMicEnabled(bool enabled, const char* source);

// Speaker volume 0.0..1.0, as the Bridge's media player sets it; changes
// publish the retained status and are stored. Loop task only.
float volume();
void setVolume(float volume);

// ES7210 mic gain step, stored; applies the next time the input opens.
// Steps 0..10 are 0..30 dB in 3 dB steps, then 33, 34.5, 36 and 37.5 dB
// (the es7210_mic_gain_t steps). Loop task only.
constexpr uint8_t kMaxMicGainStep = 14;
constexpr uint8_t kDefaultMicGainStep = 10;  // 30 dB, the former fixed gain
// Gain of a step in tenths of a dB (0..375); steps above the maximum clamp.
inline uint16_t micGainTenthsDb(uint8_t step) {
  if (step > kMaxMicGainStep) step = kMaxMicGainStep;
  return step <= 10 ? static_cast<uint16_t>(step * 30)
                    : static_cast<uint16_t>(330 + (step - 11) * 15);
}
uint8_t micGainStep();
void setMicGainStep(uint8_t step);

// The Audio page's highest volume (#182): how loud the loudest setting plays,
// in percent of the codec's scale. The board's own limit (speaker_board.h
// kVolumeLimit, Guition 60 %) until the user sets one; every sound follows
// it, the chimes too. Stored. 0 on boards without a speaker. Loop task.
constexpr uint8_t kMinVolumeLimitPercent = 20;
uint8_t volumeLimitPercent();
uint8_t defaultVolumeLimitPercent();
void setVolumeLimitPercent(uint8_t percent);

// Voice timer chimes (timer_chime.h), generated on the worker: plays the
// built-in chime `chime` `repeats` times (with a short gap) at the timer
// volume `volume` (0..1, unmuted; the media volume and mute return after it).
// It ends a clip that is playing; refused (false) while an Assist session
// listens or without a codec. stopChime() ends a running chime only. Loop task.
bool playChime(uint8_t chime, uint8_t repeats, float volume);
void stopChime();
// True while a chime plays, and while any clip plays or waits. Any task.
bool chimePlaying();
bool outputBusy();

// "audio_output" flag in the Bridge capabilities: codec found and ready.
bool bridgeCapability();

// Lip sync for a camera's sound (src/video/frame_delay_line.h): how long the
// panel's live sound still needs to reach the loudspeaker, less how much
// earlier the Bridge sent it than the camera's picture ("lead_ms" in its play
// command); 0 while no camera sound plays. Any task.
uint32_t cameraSyncDelayMs();
// "audio_input" flag in the Bridge capabilities: microphone ADC answered.
bool micCapability();
// True while the microphone is open: an Assist session records, or the wake
// word listens. The head's orange dot (home_bar.cpp) and the status card's
// row. Loop task.
bool micListening();

// The Assist card (src/ui/assist/assist_card.h, user 2026-12-12): the
// microphone records for Assist, from the wake word until the session ends.
// Any task.
bool assistCapturing();
// The voice's level while it records, 0..100, smoothed (the card's bars).
// Any task.
uint8_t micLevelPercent();
// The card's tap: ends the recording, and a start that comes for the wake
// word just cancelled is ignored. Loop task.
void cancelAssist();
// The chime right after a wake word on the panel's own speaker (a
// timer_chime id; kNoWakeChime: none) at `volume` (0..1, the panel's
// volume); audio_out sets it while the panel is an Assist speaker. It plays
// before the recording starts: the microphone and the speaker share the
// codec, so nothing of it is recorded. Loop task.
constexpr uint8_t kNoWakeChime = 0xFF;
void setWakeChime(uint8_t chime, float volume);
// Wake words detected and sent to the Bridge since boot; audio_out plays the
// wake chime on the Assist media players for each new one. Any task.
uint32_t wakeWordsHeard();

// OTA or restart: stops playback and capture, switches the amplifier off and
// releases I2S. Waits a bounded time for the worker. Later commands are
// ignored.
void shutdown(const char* reason);

}  // namespace speaker

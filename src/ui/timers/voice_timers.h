#pragma once

// Voice timers on the panel (voice_timer_contract.h): the timer list the
// Bridge sends, the finished timers waiting for their alert, the chosen
// sound, and the requests the panel's controls send to the Bridge. No LVGL
// here; timer_ui.h shows them.
//
// Threading: everything runs on the Arduino loop task (the MQTT inbound
// drainer and the sealed command channel both deliver there).

#include <stddef.h>
#include <stdint.h>

#include "src/audio/voice_timer_contract.h"

namespace voice_timers {

// Every board: the timers come from Home Assistant through the Bridge; the
// alarm rings on the Audio page's speakers (audio_out.h).
bool supported();

// A timer message on the Assist command topic; false for anything else
// (the microphone commands go on to assist_contract.h).
bool handleCommandPayload(const uint8_t* payload, size_t length);

// Bumped by every list change (not by the countdown).
uint32_t generation();
uint8_t count();
// Timer i of the list, soonest first (voice_timer::sortSoonest), with its
// seconds left now; false past the end.
bool timerAt(uint8_t index, voice_timer::Timer* out, uint32_t* left_s);
// The first timer: the running one with the fewest seconds left, else the
// first paused one; false without timers.
bool nextTimer(voice_timer::Timer* out, uint32_t* left_s);

// A running timer the Bridge never reported finished (lost link) finishes
// on the panel's own count a few seconds after 0:00. Rate-limited; call from
// the awake and the sleep loop.
void checkExpired();

// Finished timers, oldest first, until the alert takes them. Each timer
// rings once, however often its timer_done arrives.
bool takeFinished(voice_timer::Timer* out);
bool hasFinished();

// The sound for finished timers (voice_timer::kSoundIds index), as the
// Audio page keeps it (audio_out.h): an own sound the Bridge does not list
// (gone, or no Bridge list yet) rings with the default chime instead.
uint8_t sound();
// The own sound's file name for kSoundBridge, else "".
const char* soundFile();
// The timer's boost on the speakers' volume in percent (100..200).
uint8_t boostPercent();

// The user's own sounds the Bridge listed (voice_timer "timer_files").
bool filesKnown();
uint8_t fileCount();
const char* fileAt(uint8_t index);

// Requests to the Bridge ({base}/stat/assist_timer); false when nothing
// could be queued (no Bridge connection, invalid argument).
bool requestStart(uint32_t seconds, const char* name = nullptr);
// op: pause, resume, cancel or speak.
bool requestAction(const char* op, const char* id);
// The own sound (soundFile()) for timer `id`, or voice_timer::kListenId.
bool requestPlaySound(const char* id);
// The own sounds again (the Audio page opened); at most every few seconds.
void requestFiles();
bool requestAdd(const char* id, uint32_t seconds);

}  // namespace voice_timers

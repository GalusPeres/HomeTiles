#pragma once

#include <stddef.h>
#include <stdint.h>

// The Assist card (user 2026-12-12, mockup build/design-mockups/
// assist-listen): in the middle of the screen while Assist runs, as large as
// the timer alert card. Its head the alert card's (the microphone in Assist's
// blue circle, "Assist", the chosen pipeline's name under it), a line inset
// like the status card's, then: ten bars like the Media popup's that follow
// the voice and "Listening ...", what was heard with three dots, and the
// answer. A tap anywhere closes it and ends the recording. It opens as soon
// as the microphone records (speaker::assistCapturing()); the Bridge adds the
// name, the texts and the end (assist_view_contract.h). Loop task.
namespace assist_card {

// Assist's blue: the card, its bars and the head's microphone dot.
constexpr uint32_t kAssistBlue = 0x4DA3FF;

// An Assist command that is a card view; false for every other command.
bool handleCommandPayload(const uint8_t* payload, size_t length);
// Follows the recording; draws, times out and closes the card.
void service();
// The same while the display sleeps: true when Assist woke it.
bool serviceSleep();
// Closes the card (a screen change, sleep).
void hide();
// The card is on the screen.
bool showing();

}  // namespace assist_card

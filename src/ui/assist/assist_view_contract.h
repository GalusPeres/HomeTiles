#pragma once

// What the Bridge tells the panel's Assist card (assist_card.h, HomeTiles
// Bridge assist_view.py). {base}/cmnd/assist, Bridge -> panel, sealed on the
// encrypted command channel (data name "assist") once paired:
//   {"v":1,"op":"view","state":"run","pipeline":"Home Assistant"}
//   {"v":1,"op":"view","state":"heard","text":"Set a timer for five minutes"}
//   {"v":1,"op":"view","state":"answer","text":"Timer set for 5 minutes."}
//   {"v":1,"op":"view","state":"end"}
// Pure and host-testable.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "src/audio/voice_timer_contract.h"
#include "src/core/json_scan.h"

namespace assist_view {

constexpr size_t kMaxPayloadBytes = 1024;
constexpr size_t kMaxTextBytes = 400;
constexpr size_t kMaxPipelineBytes = 64;

enum class State : uint8_t { None, Run, Heard, Answer, End };

struct View {
  State state = State::None;
  char text[kMaxTextBytes] = {};
  char pipeline[kMaxPipelineBytes] = {};
};

inline bool spanIs(const char* json, int begin, int end, const char* word) {
  const size_t length = strlen(word);
  return static_cast<size_t>(end - begin) == length && strncmp(json + begin, word, length) == 0;
}

// A NUL-terminated Assist command that is a card view ("op":"view").
inline bool isView(const char* json, size_t length) {
  if (!json || length == 0 || length > kMaxPayloadBytes) return false;
  int begin = 0, end = 0;
  return hometiles_json::stringSpan(json, static_cast<int>(length), "op", &begin, &end) &&
         spanIs(json, begin, end, "view");
}

// The view in `json`; false for anything that is not a valid one.
inline bool parse(const char* json, size_t length, View* out) {
  if (!out || !isView(json, length)) return false;
  *out = View{};
  const int n = static_cast<int>(length);
  int begin = 0, end = 0;
  if (!hometiles_json::stringSpan(json, n, "state", &begin, &end)) return false;
  if (spanIs(json, begin, end, "run")) out->state = State::Run;
  else if (spanIs(json, begin, end, "heard")) out->state = State::Heard;
  else if (spanIs(json, begin, end, "answer")) out->state = State::Answer;
  else if (spanIs(json, begin, end, "end")) out->state = State::End;
  else return false;
  if (hometiles_json::stringSpan(json, n, "text", &begin, &end)) {
    voice_timer::unescape(json, begin, end, out->text, sizeof(out->text));
  }
  if (hometiles_json::stringSpan(json, n, "pipeline", &begin, &end)) {
    voice_timer::unescape(json, begin, end, out->pipeline, sizeof(out->pipeline));
  }
  return true;
}

}  // namespace assist_view

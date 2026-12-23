#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Minimal, allocation-free scanners for the flat Home Assistant state payloads.
// The renderers and popups only need a handful of top-level fields, so they scan
// the payload in place instead of building a document. This header holds the
// shared primitives; every caller wraps them for its own string type.
//
// The scanners return offsets into the caller's buffer and never copy, so they
// can run on a payload that is only borrowed for the duration of one call.
// `json` must be NUL-terminated; `length` only bounds the scan.
namespace hometiles_json {

// A quote is a string delimiter only when the immediately preceding run of
// backslashes has even length. An odd run escapes the quote, while an even run
// ends with an escaped backslash and leaves the quote unescaped.
inline bool isUnescapedQuote(const char* json, int index) {
  if (!json || index < 0 || json[index] != '"') return false;
  int backslash_count = 0;
  for (int i = index - 1; i >= 0 && json[i] == '\\'; --i) {
    ++backslash_count;
  }
  return (backslash_count & 1) == 0;
}

// Offset of the value behind the key whose opening quote is at `found`.
inline int valueBehindKey(const char* json, int length, int found) {
  int pos = found;
  while (pos < length && json[pos] != ':') ++pos;
  if (pos >= length) return -1;
  ++pos;
  while (pos < length && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
  return pos < length ? pos : -1;
}

// Offset of the opening quote of the first `"key"`, or -1. A plain substring
// match, which is what the historical HomeTiles scanners did: the payloads are
// flat, so a key name cannot collide with a nested object member.
inline int keyOffset(const char* json, int length, const char* key) {
  if (!json || length <= 0 || !key || !*key) return -1;
  const size_t key_length = strlen(key);
  // Quoted key plus the two quotes.
  const size_t pattern_length = key_length + 2;
  if (static_cast<size_t>(length) < pattern_length) return -1;
  const size_t limit = static_cast<size_t>(length) - pattern_length;
  for (size_t i = 0; i <= limit; ++i) {
    // Every string of the payload starts here: its first letter rules most out.
    if (json[i] != '"' || json[i + 1] != key[0]) continue;
    if (memcmp(json + i + 1, key, key_length) != 0) continue;
    if (json[i + 1 + key_length] == '"') return static_cast<int>(i);
  }
  return -1;
}

// The colon behind the first `"key"`, or nullptr.
inline const char* colonBehindKey(const char* json, const char* key) {
  if (!json || !key) return nullptr;
  const int found = keyOffset(json, static_cast<int>(strlen(json)), key);
  return found < 0 ? nullptr : strchr(json + found + strlen(key) + 2, ':');
}

// Offset of the first character after `"key":` and the blanks behind the colon,
// or -1 when the key is absent.
inline int valueOffset(const char* json, int length, const char* key) {
  const int found = keyOffset(json, length, key);
  return found < 0 ? -1 : valueBehindKey(json, length, found);
}

struct Key {
  const char* text;
  uint8_t length;
  template <size_t N>
  constexpr Key(const char (&name)[N]) : text(name), length(static_cast<uint8_t>(N - 1)) {}
};

// valueOffset() of several keys in one walk, with the same answers. A list
// entry with a dozen fields was read a dozen times to its end otherwise, once
// for each spelling it does not carry (168 hours of a forecast: 2.3 M of the
// 6.5 M instructions of a weather message, 2026-12-23). Keys below 32 letters.
template <size_t N>
inline void valueOffsets(const char* json, int length, const Key (&keys)[N], int (&out)[N]) {
  uint32_t lengths = 0;
  for (size_t k = 0; k < N; ++k) {
    out[k] = -1;
    lengths |= 1UL << keys[k].length;
  }
  if (!json || length <= 0) return;
  bool seen[N] = {};
  int open = -1;  // the last quote; the text up to the next one is a key or not
  for (int i = 0; i < length; ++i) {
    if (json[i] != '"') continue;
    const int word = i - open - 1;
    if (open >= 0 && word < 32 && (lengths >> word) & 1U) {
      for (size_t k = 0; k < N; ++k) {
        if (keys[k].length != word || seen[k] || json[open + 1] != keys[k].text[0] ||
            memcmp(json + open + 1, keys[k].text, static_cast<size_t>(word)) != 0) {
          continue;
        }
        seen[k] = true;
        out[k] = valueBehindKey(json, length, open);
        break;
      }
    }
    open = i;
  }
}

// Span of a quoted string value, excluding the quotes. Escaped quotes stay
// inside the value instead of ending it.
inline bool stringSpanAt(const char* json, int length, int pos, int* begin, int* end) {
  if (pos < 0 || json[pos] != '"') return false;
  const int start = pos + 1;
  bool escaped = false;
  for (int i = start; i < length; ++i) {
    const char c = json[i];
    if (escaped) {
      escaped = false;
      continue;
    }
    if (c == '\\') {
      escaped = true;
      continue;
    }
    if (c == '"') {
      if (begin) *begin = start;
      if (end) *end = i;
      return true;
    }
  }
  return false;
}

inline bool stringSpan(const char* json, int length, const char* key,
                       int* begin, int* end) {
  return stringSpanAt(json, length, valueOffset(json, length, key), begin, end);
}

// Span of an object value, including the surrounding braces. Braces inside
// strings do not change the nesting depth.
inline bool objectSpan(const char* json, int length, const char* key,
                       int* begin, int* end) {
  const int pos = valueOffset(json, length, key);
  if (pos < 0 || json[pos] != '{') return false;
  int depth = 0;
  bool in_string = false;
  for (int i = pos; i < length; ++i) {
    const char c = json[i];
    if (c == '"' && isUnescapedQuote(json, i)) in_string = !in_string;
    if (in_string) continue;
    if (c == '{') {
      ++depth;
    } else if (c == '}') {
      --depth;
      if (depth == 0) {
        if (begin) *begin = pos;
        if (end) *end = i + 1;
        return true;
      }
    }
  }
  return false;
}

// Offset of the opening bracket of an array value, or -1 when `key` does not
// hold an array.
inline int arrayStart(const char* json, int length, const char* key) {
  const int pos = valueOffset(json, length, key);
  return (pos >= 0 && json[pos] == '[') ? pos : -1;
}

// A plain decimal number of up to seven digits ("21.5", "-3", "0"), as nearly
// every payload number is. Digits and power of ten are exact as floats, so the
// one division rounds like strtof(), which works through its general big-number
// path for each. Anything else (exponent, more digits, "inf") returns false.
inline bool shortNumber(const char* text, float* out, const char** stop = nullptr) {
  static constexpr float kPowers[] = {1.0f, 1e1f, 1e2f, 1e3f, 1e4f, 1e5f, 1e6f, 1e7f};
  const bool negative = *text == '-';
  if (negative) ++text;
  uint32_t digits = 0;
  int count = 0;
  int decimals = 0;
  bool point = false;
  for (;; ++text) {
    const char c = *text;
    if (c >= '0' && c <= '9') {
      if (++count > 7) return false;
      digits = digits * 10U + static_cast<uint32_t>(c - '0');
      if (point) ++decimals;
    } else if (c == '.' && !point && count) {
      point = true;
    } else {
      break;
    }
  }
  if (!count || !(*text == ',' || *text == '}' || *text == ']' || *text == ' ' || *text == '\0')) return false;
  const float value = static_cast<float>(digits) / kPowers[decimals];
  *out = negative ? -value : value;
  if (stop) *stop = text;
  return true;
}

// strtof() for the numbers of a payload list: the short ones the quick way.
inline float listNumber(const char* text, char** end) {
  float value = 0.0f;
  const char* stop = nullptr;
  if (!shortNumber(text, &value, &stop)) return strtof(text, end);
  if (end) *end = const_cast<char*>(stop);
  return value;
}

// Parses a bare number. A quoted number is rejected here; callers that accept
// both formats fall back to their string scanner.
inline bool numberAt(const char* json, int pos, float* out) {
  if (pos < 0) return false;
  const char* start = json + pos;
  float plain = 0.0f;
  if (shortNumber(start, &plain)) {
    if (out) *out = plain;
    return true;
  }
  char* parse_end = nullptr;
  const float value = strtof(start, &parse_end);
  if (!parse_end || parse_end == start) return false;
  if (out) *out = value;
  return true;
}

inline bool number(const char* json, int length, const char* key, float* out) {
  return numberAt(json, valueOffset(json, length, key), out);
}

// Iterates the objects of an array value in place. `cursor` starts at the offset
// arrayStart() returned, or at 0 for the bracket-free inner text of an array,
// and is advanced past each object. Returns false at the closing bracket or at
// the end of the buffer. Braces inside strings are ignored.
inline bool nextObjectInArray(const char* json, int length, int* cursor,
                              int* begin, int* end) {
  if (!json || !cursor || *cursor < 0) return false;
  bool in_string = false;
  int depth = 0;
  int start = -1;
  for (int i = *cursor; i < length; ++i) {
    const char c = json[i];
    if (c == '"' && isUnescapedQuote(json, i)) in_string = !in_string;
    if (in_string) continue;
    if (c == ']' && depth == 0) {
      *cursor = i + 1;
      return false;
    }
    if (c == '{') {
      if (depth == 0) start = i;
      ++depth;
    } else if (c == '}') {
      --depth;
      if (depth == 0 && start >= 0) {
        if (begin) *begin = start;
        if (end) *end = i + 1;
        *cursor = i + 1;
        return true;
      }
    }
  }
  *cursor = length;
  return false;
}

}  // namespace hometiles_json

#pragma once

// The volume bars' curve (user 2026-12-11, mockup build/design-mockups/
// media-power): most music plays quietly, so the first two thirds of a bar
// hold 0..30 % and the last third 30..100 %. On V2's popup bar one percent
// up to 30 % is 8.7 px instead of 2.6 px. The number beside the bar and the
// value sent to Home Assistant stay the real volume. Shared by the Media
// popup and the Media tile's volume box.
namespace volume_curve {

constexpr float kKneePosition = 2.0f / 3.0f;
constexpr float kKneeVolume = 0.30f;

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// The volume (0..1) at a place on the bar (0..1).
inline float volume_at(float position) {
  const float p = clamp01(position);
  if (p <= kKneePosition) return p / kKneePosition * kKneeVolume;
  return kKneeVolume + (p - kKneePosition) / (1.0f - kKneePosition) * (1.0f - kKneeVolume);
}

// The place on the bar (0..1) of a volume (0..1).
inline float position_of(float volume) {
  const float v = clamp01(volume);
  if (v <= kKneeVolume) return v / kKneeVolume * kKneePosition;
  return kKneePosition + (v - kKneeVolume) / (1.0f - kKneeVolume) * (1.0f - kKneePosition);
}

// Whole percent as the number and Home Assistant show it.
inline int percent_at(float position) {
  const int pct = static_cast<int>(volume_at(position) * 100.0f + 0.5f);
  return pct < 0 ? 0 : (pct > 100 ? 100 : pct);
}

}  // namespace volume_curve

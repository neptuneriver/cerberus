#pragma once

namespace hound_core {

// The face and the animation use the same scale. Zero is the start, one is the end.
inline float clamp01(float value) { return value < 0 ? 0 : value > 1 ? 1 : value; }

inline float lerp(float start, float end, float fraction) {
  return start + (end - start) * fraction;
}

// Slow the change near both ends so a moving part doesn't stop abruptly.
inline float ease(float fraction) {
  const float t = clamp01(fraction);
  return t * t * (3 - 2 * t);
}

}  // namespace hound_core

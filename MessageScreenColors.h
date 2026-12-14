#pragma once
#include <stdint.h>

struct MessageScreenColors {
  uint16_t background = 0;
  bool darkInk = false;

  constexpr uint16_t textInk(uint16_t original) const {
    return darkInk ? 0 : original;
  }
};

// Use the full monotonic timestamp: 7000 does not divide the 32-bit millis() range.
constexpr MessageScreenColors messageScreenColors(bool asleep, bool hasUnplayedMessage, uint64_t timeMs) {
  if (!asleep || !hasUnplayedMessage) return {};
  constexpr uint32_t periodMs = 7000, fadeMs = 500;
  const uint32_t phase = timeMs % periodMs;
  if (phase < 5000) return {};
  if (phase >= 5500 && phase < 6500) return {0xffff, true};

  const uint32_t level = phase < 5500 ? phase - 5000 : periodMs - phase;
  const uint32_t rb = (31 * level + fadeMs / 2) / fadeMs;
  const uint32_t g = (63 * level + fadeMs / 2) / fadeMs;
  return {uint16_t((rb << 11) | (g << 5) | rb), level >= fadeMs / 2};
}

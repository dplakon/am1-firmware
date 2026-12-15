#pragma once
#include <stdint.h>

struct MessageScreenColors {
  uint16_t background = 0;
  bool invertText = false;

  constexpr uint16_t textColor(uint16_t original = 0xffff) const {
    return invertText ? 0 : original;
  }
};

constexpr MessageScreenColors messageScreenColors(bool hasUnplayedMessage, uint32_t timeMs) {
  if (!hasUnplayedMessage) return {};

  // A 2048 ms triangle repeats exactly across the 32-bit millis() rollover.
  constexpr unsigned halfCycleMs = 1024;
  const unsigned phase = timeMs % (2 * halfCycleMs);
  const unsigned rise = phase <= halfCycleMs ? phase : 2 * halfCycleMs - phase;
  const unsigned red   = 28 + (3 * rise + halfCycleMs / 2) / halfCycleMs;
  const unsigned green = 55 + (6 * rise + halfCycleMs / 2) / halfCycleMs;
  const unsigned blue  = 23 + (4 * rise + halfCycleMs / 2) / halfCycleMs;
  return {uint16_t((red << 11) | (green << 5) | blue), true};
}

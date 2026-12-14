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
  // The high 5/6/5 bits of sand (200,165,105) and cream (255,240,210)
  // give channel ranges 25..31, 41..60 and 13..26. Round each independently.
  const unsigned red   = 25 + (6 * rise + halfCycleMs / 2) / halfCycleMs;
  const unsigned green = 41 + (19 * rise + halfCycleMs / 2) / halfCycleMs;
  const unsigned blue  = 13 + (13 * rise + halfCycleMs / 2) / halfCycleMs;
  return {uint16_t((red << 11) | (green << 5) | blue), true};
}

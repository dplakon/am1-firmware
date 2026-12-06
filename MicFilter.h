#pragma once
#include <stdint.h>
#include <algorithm>
#include "AudioLimits.h"
#include "VoiceFilter.h"

namespace am1 {
class MicFilter {
  VoiceFilter voice;
  float previousInput = 0, previousOutput = 0;

public:
  MicFilter() { voice.configure(am1audio::sampleRate,6,2); }

  void reset() {
    previousInput = previousOutput = 0;
    voice.reset();
  }

  int16_t process(int32_t raw, float gain, bool& clipped) {
    // Keep headroom in float until the final conversion to PCM16.
    constexpr float makeupGain = 1.5848932f; // +4 dB approximates the audition's level matching.
    const float input = float(raw) / 2147483648.0f;
    const float dcBlocked = input - previousInput + 0.995f * previousOutput;
    previousInput = input;
    previousOutput = dcBlocked;
    const float value = 32768.0f * makeupGain * voice.process(dcBlocked * gain);
    if (value > 32767 || value < -32768) clipped = true;
    return int16_t(std::clamp(value, -32768.0f, 32767.0f));
  }
};
}

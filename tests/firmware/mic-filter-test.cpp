#include "../../MicFilter.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>

namespace {
constexpr int rate = am1audio::sampleRate;
constexpr float micGain = 4.0f;
constexpr double twoPi = 6.283185307179586;

double steadyRms(int frequency, double amplitude) {
  am1::MicFilter filter;
  bool clipped = false;
  double power = 0;
  for (int i = 0; i < rate; ++i) {
    // Ramp into the tone to measure the steady-state response.
    const double ramp = std::min(1.0, i / (0.05 * rate));
    const double wave = ramp * amplitude * std::sin(twoPi * frequency * i / rate);
    const auto raw = int32_t(wave * 2147483648.0 / micGain);
    const double output = filter.process(raw, micGain, clipped) / 32768.0;
    if (i >= rate / 2) power += output * output;
  }
  assert(!clipped);
  return std::sqrt(power / (rate / 2));
}

double db(double ratio) { return 20 * std::log10(ratio); }
}

int main() {
  // Quiet tones stay under the compressor knee, exposing the EQ response.
  constexpr double amplitude = 0.02;
  const double unprocessedRms = amplitude / std::sqrt(2.0);
  constexpr double makeupDb = 4;
  assert(std::abs(db(steadyRms(375, amplitude) / unprocessedRms) - (makeupDb - 6)) < 0.15);
  assert(std::abs(db(steadyRms(3000, amplitude) / unprocessedRms) - (makeupDb + 6)) < 0.15);

  // Above the knee a 6 dB input change becomes 3 dB at the output.
  assert(std::abs(db(steadyRms(1000, 0.7) / steadyRms(1000, 0.35)) - 3.01) < 0.1);

  am1::MicFilter filter;
  bool clipped = false;
  assert(filter.process(std::numeric_limits<int32_t>::max(), micGain, clipped) == 32767);
  assert(clipped);
  filter.reset();
  clipped = false;
  assert(filter.process(0, micGain, clipped) == 0 && !clipped);
  assert(filter.process(std::numeric_limits<int32_t>::min(), micGain, clipped) == -32768);
  assert(clipped);
  std::cout << "Mic EQ, compression, reset and PCM saturation passed\n";
}

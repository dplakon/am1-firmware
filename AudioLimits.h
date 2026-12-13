#pragma once
#include <stdint.h>
// Shared capture, storage and wire-format limits. A 60s WAV fits the device server's
// standard 4.5 MB HTTP payload ceiling without expanding the RAM audio queue.
namespace am1audio {
constexpr uint32_t sampleRate=32000;
constexpr uint32_t maxSeconds=60;
constexpr uint32_t maxDurationMs=maxSeconds*1000;
constexpr uint32_t maxFrames=sampleRate*maxSeconds;
constexpr uint32_t minFrames=sampleRate/2;
constexpr uint32_t maxWavBytes=maxFrames*2+44;
constexpr uint32_t transferTimeoutMs=180000;
static_assert(maxWavBytes<4500000,"Audio exceeds the device server's standard HTTP payload limit");
}

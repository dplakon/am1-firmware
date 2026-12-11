#pragma once
#include "../v2-gfx-support/Arduino.h"
#include <freertos/task.h>

// Use virtual milliseconds in both the microphone fixture and the in-memory SD mock.
#define AM1_TEST_EXTERNAL_CLOCK
inline uint32_t millis() {
  using namespace captureClock;
  std::lock_guard<std::mutex> lock(mutex);
  return static_cast<uint32_t>(isWorker ? workerWakeMs : foregroundMs);
}

inline void delay(unsigned ms) {
  using namespace captureClock;
  std::unique_lock<std::mutex> lock(mutex);
  if (isWorker) {
    workerWakeMs += ms;
    changed.notify_all();
    changed.wait(lock, [] { return foregroundMs >= workerWakeMs; });
  } else {
    foregroundMs += ms;
    changed.notify_all();
    // Return after every capture read due during this delay has finished.
    changed.wait(lock, [] { return !running || workerWakeMs > foregroundMs; });
  }
}

// MicRecorder drives the unused speaker pin low after stopping.
constexpr int OUTPUT = 1, LOW = 0;
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}

#pragma once
// Separate host threads run capture and SD open. Foreground delay drives the clock.
#include <freertos/FreeRTOS.h>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <cstring>
#include <cassert>

inline std::thread captureThread,openThread;
inline bool failTask = false,failOpenTask=false;
namespace captureClock {
inline std::mutex mutex;
inline std::condition_variable changed;
inline uint64_t foregroundMs = 0, workerWakeMs = 0;
inline bool running = false;
inline thread_local bool isWorker = false;
}

inline int xTaskCreatePinnedToCore(void (*task)(void*), const char* name, unsigned, void* context, int, void*, int) {
  if (failTask) return 0;
  if (!strcmp(name,"am1-open")) {
    assert(captureThread.joinable());
    if(failOpenTask)return 0;
    if(openThread.joinable())openThread.join();
    openThread=std::thread(task,context);
    return pdPASS;
  }
  if (captureThread.joinable()) captureThread.join();
  std::lock_guard<std::mutex> lock(captureClock::mutex);
  captureClock::workerWakeMs = captureClock::foregroundMs;
  captureClock::running = true;
  captureThread = std::thread([task, context] {
    captureClock::isWorker = true;
    task(context);
    std::lock_guard<std::mutex> lock(captureClock::mutex);
    captureClock::running = false;
    captureClock::changed.notify_all();
  });
  return pdPASS;
}

// The task returns directly after deleting itself.
inline void vTaskDelete(void*) {}

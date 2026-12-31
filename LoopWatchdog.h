#pragma once
#include <stdint.h>
#ifdef ARDUINO_ARCH_ESP32
#include <esp_task_wdt.h>
#endif

namespace am1 {
// Core 3.3.12 initializes the task watchdog with CPU0 idle subscribed.
// Keep that subscription and monitor the current (Arduino loop) task too.
inline bool watchdogTimeout(uint32_t milliseconds) {
  const esp_task_wdt_config_t config{milliseconds,1,true};
  return esp_task_wdt_reconfigure(&config)==ESP_OK;
}
inline void loopProgress() { esp_task_wdt_reset(); }
inline bool startLoopWatchdog() {
  return watchdogTimeout(30000) && esp_task_wdt_add(nullptr)==ESP_OK && esp_task_wdt_reset()==ESP_OK;
}
// Only after physical confirmation. Erase and mkfs are blocking calls.
// Every exit from the destructive reset path goes directly to restart.
inline bool allowCardFormat() {
  return watchdogTimeout(180000) && esp_task_wdt_reset()==ESP_OK;
}
}

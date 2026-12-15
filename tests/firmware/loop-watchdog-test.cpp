#include <cassert>
#include <cstdint>
#include <cstddef>
#define ESP_OK 0
struct esp_task_wdt_config_t { uint32_t timeout_ms,idle_core_mask; bool trigger_panic; };
static uint32_t now,deadline,timeout;
static bool subscribed;
static int esp_task_wdt_reconfigure(const esp_task_wdt_config_t* config) {
  assert(config->trigger_panic && config->idle_core_mask==1);
  timeout=config->timeout_ms;
  return ESP_OK;
}
static int esp_task_wdt_add(void* task) {
  assert(task==nullptr);
  subscribed=true;
  return ESP_OK;
}
static int esp_task_wdt_reset() {
  assert(subscribed);
  deadline=now+timeout;
  return ESP_OK;
}
#include "../../LoopWatchdog.h"
int main() {
  assert(am1::startLoopWatchdog());
  assert(deadline==30000);
  for(int i=0;i<120;i++) {
    now+=1000;
    assert(now<deadline);
    am1::loopProgress();
  }
  now+=30001;
  assert(now>deadline); // A stopped main task misses the normal deadline.
  assert(am1::allowCardFormat());
  assert(timeout==180000);
  now+=90000;
  assert(now<deadline);
  am1::loopProgress();
  now+=timeout+1;
  assert(now>deadline);
}

#pragma once
#include <nvs_flash.h>

namespace am1 {
inline esp_err_t nvsStartupStatus=ESP_ERR_INVALID_STATE;
}

extern "C" esp_err_t __real_nvs_flash_init();
extern "C" esp_err_t __wrap_nvs_flash_init() {
  // Arduino's initArduino() reformats NVS on NO_FREE_PAGES or NEW_VERSION_FOUND.
  // Preserve the error for setup() and keep the core out of its erase path.
  am1::nvsStartupStatus=__real_nvs_flash_init();
  return am1::nvsStartupStatus==ESP_OK ? ESP_OK : ESP_FAIL;
}

inline bool nvsStarted() {
  // Missing --wrap=nvs_flash_init must be a link error, not an unsafe build.
  auto* volatile requiredLinkSymbol=&__real_nvs_flash_init;
  return requiredLinkSymbol && am1::nvsStartupStatus==ESP_OK;
}

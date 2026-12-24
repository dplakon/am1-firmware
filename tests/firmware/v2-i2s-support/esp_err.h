#pragma once
// ESP-IDF results used by audio setup and nonblocking transfers.
using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_TIMEOUT = 0x107;

inline const char* esp_err_to_name(esp_err_t error) {
  if (error == ESP_OK) return "ESP_OK";
  if (error == ESP_ERR_NO_MEM) return "ESP_ERR_NO_MEM";
  if (error == ESP_ERR_TIMEOUT) return "ESP_ERR_TIMEOUT";
  return "ESP_FAIL";
}

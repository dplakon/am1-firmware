#pragma once

using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
inline const char* esp_err_to_name(esp_err_t) { return "ESP_FAIL"; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback();
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot();

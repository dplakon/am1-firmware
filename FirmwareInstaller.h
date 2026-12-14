#pragma once
#include <Update.h>
#include <esp_ota_ops.h>
#include "DeviceIdentity.h"
#include "DeviceTransport.h"
#include "FirmwareCryptoMbedTls.h"
#include "FirmwareUpdater.h"
#include "FirmwareUpdateStore.h"

namespace am1firmware {
struct FirmwareInstallDevice {
  static double randomUnit() { return double(esp_random()) / UINT32_MAX; }
  static void newRequestId(char (&id)[37]) { am1app::freshUuid(id); }
  static bool begin(uint32_t length) {
    const auto* slot = esp_ota_get_next_update_partition(nullptr);
    return slot && slot != esp_ota_get_running_partition() && length <= slot->size && Update.begin(length, U_FLASH);
  }
  static bool write(uint8_t* bytes, size_t length) { return Update.write(bytes, length) == length; }
  static void abort() { if (Update.isRunning()) Update.abort(); }
  static bool selectBootPartition() {
    // Require Update to have flushed the exact declared length before activating.
    return Update.isFinished() && Update.end();
  }
  static void log(const char* event, const char* requestId, const char* releaseId,
                  uint32_t sequence, uint32_t chunk, const char* outcome) {
    Serial.printf("[OTA] {\"event\":\"%s\",\"request_id\":\"%s\",\"release_id\":\"%s\","
                  "\"sequence\":%lu,\"chunk\":%lu,\"outcome\":\"%s\"}\n",
                  event, requestId, releaseId, (unsigned long)sequence, (unsigned long)chunk, outcome);
  }
};

inline am1::RunningFirmwareRelease runningFirmware() {
  am1::RunningFirmwareRelease running{};
  static_assert(sizeof(am1::firmwareReleaseTarget) <= sizeof(running.target));
  memcpy(running.target, am1::firmwareReleaseTarget, sizeof(am1::firmwareReleaseTarget));
  running.sequence = am1::firmwareReleaseSequence;
  running.applicationSlotBytes = am1::applicationSlotBytes;
  return running;
}

using DeviceFirmwareUpdater = FirmwareUpdater<DeviceTransport, MbedTlsFirmwareSha256,
                                              am1::FirmwareUpdateStore, FirmwareInstallDevice>;
} // namespace am1firmware

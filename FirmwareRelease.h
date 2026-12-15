#pragma once
#include <stdint.h>
#include <stdio.h>

#if !defined(AM1_FIRMWARE_RELEASE_SEQUENCE) || !defined(AM1_FIRMWARE_RELEASE_VERSION)
#error "Stamp this build with -DAM1_FIRMWARE_RELEASE_SEQUENCE and -DAM1_FIRMWARE_RELEASE_VERSION (quoted label)"
#endif

namespace am1 {
// The Python size gate reads these same target/slot pairs.
#define AM1_STRINGIFY_VALUE(value) #value
#define AM1_STRINGIFY(value) AM1_STRINGIFY_VALUE(value)
#define AM1_APPLICATION_SLOT(target, bytes) \
  constexpr char firmwareImageStamp[] = "AM1-IMAGE-v1|" #target "|" AM1_FIRMWARE_RELEASE_VERSION "|" AM1_STRINGIFY(AM1_FIRMWARE_RELEASE_SEQUENCE); \
  constexpr char firmwareReleaseTarget[] = #target; \
  constexpr uint32_t applicationSlotBytes = bytes;

#if defined(ARDUINO_ADAFRUIT_FEATHER_ESP32S3)
AM1_APPLICATION_SLOT(adafruit_feather_esp32s3_4mb_psram, 1966080)
#if defined(ARDUINO_ARCH_ESP32) && !defined(ARDUINO_PARTITION_min_spiffs)
#error "For the 4 MB Feather, build with esp32:esp32:adafruit_feather_esp32s3:PartitionScheme=min_spiffs,PSRAM=enabled"
#endif
#elif defined(ARDUINO_ADAFRUIT_FEATHER_ESP32S3_NOPSRAM)
AM1_APPLICATION_SLOT(adafruit_feather_esp32s3_8mb_nopsram, 3342336)
#if defined(ARDUINO_ARCH_ESP32) && !defined(ARDUINO_PARTITION_default_8MB)
#error "For the 8 MB Feather, build with esp32:esp32:adafruit_feather_esp32s3_nopsram:PartitionScheme=default_8MB"
#endif
#elif defined(ARDUINO_ARCH_ESP32)
#error "Select a supported Adafruit Feather ESP32-S3 board for the firmware release."
#endif
#undef AM1_APPLICATION_SLOT
constexpr bool decimalSequence(const char* value) {
  if (*value=='0') return false;
  for (; *value; ++value) if (*value<'0' || *value>'9') return false;
  return true;
}
static_assert(decimalSequence(AM1_STRINGIFY(AM1_FIRMWARE_RELEASE_SEQUENCE)), "Use a decimal release sequence without leading zeros");
#undef AM1_STRINGIFY
#undef AM1_STRINGIFY_VALUE

static_assert((AM1_FIRMWARE_RELEASE_SEQUENCE) >= 1 && (AM1_FIRMWARE_RELEASE_SEQUENCE) <= 2147483647,
              "AM1_FIRMWARE_RELEASE_SEQUENCE must be an integer from 1 to 2147483647");
constexpr int32_t firmwareReleaseSequence{AM1_FIRMWARE_RELEASE_SEQUENCE};
constexpr char firmwareReleaseVersion[] = AM1_FIRMWARE_RELEASE_VERSION;

template<size_t length>
constexpr bool validFirmwareReleaseVersion(const char (&version)[length]) {
  if (length < 2 || length > 33 || version[length - 1] != '\0') return false;
  for (size_t index = 0; index < length - 1; ++index) {
    const char c = version[index];
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
          c == '.' || c == '_' || c == '-')) return false;
  }
  return true;
}
static_assert(validFirmwareReleaseVersion(firmwareReleaseVersion),
              "AM1_FIRMWARE_RELEASE_VERSION must contain 1 to 32 characters from [0-9A-Za-z._-]");

// Includes room for a 32-character version, 10-digit sequence and 16-character partition label.
constexpr size_t firmwareBootLineBytes = 192;
inline void formatFirmwareBootLine(char (&line)[firmwareBootLineBytes], const char* target,
                                   const char* partitionLabel, const char* otaState) {
  snprintf(line, sizeof(line), "[BOOT] firmware target=%s version=%s sequence=%ld partition=%s ota_state=%s",
           target, firmwareReleaseVersion, static_cast<long>(firmwareReleaseSequence),
           partitionLabel, otaState);
}
}

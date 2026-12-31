#!/usr/bin/env bash
set -euo pipefail
# Show every warning. Keep reviewed warnings visible while gating new errors
# and any warning outside the reviewed locations.
report=$(mktemp)
trap 'rm -f "$report"' EXIT
cppcheck --quiet --language=c++ --std=c++17 --platform=unix32 --enable=warning,performance \
  -DARDUINO_ADAFRUIT_FEATHER_ESP32S3 -DARDUINO_ARCH_ESP32 -DARDUINO_PARTITION_min_spiffs \
  -DAM1_FIRMWARE_RELEASE_SEQUENCE=11 '-DAM1_FIRMWARE_RELEASE_VERSION="r14"' \
  --template='{file}:{line}:{severity}:{id}: {message}' ./*.cpp ./am1-firmware.ino 2>&1 | tee "$report"
awk -F: '
  # validUpdateError stops at the NUL in this string literal.
  $1 == "FirmwareUpdateRecord.h" && $2 == 46 && $4 == "arrayIndexOutOfBounds" && /code\[15\]/ {next}
  $3 == "error" {fail=1}
  $3 == "warning" {
    if ($1 == "MessageReceiver.h" && $2 == 164 && $4 == "uninitMemberVar" && /::wav/) next
    if ($1 == "Storage.h" && $4 == "duplInheritedMember" && ($2 == 175 || $2 == 264 || $2 == 265)) next
    if ($1 == "Storage.h" && $2 == 134 && $4 == "selfAssignment") next
    if ($1 == "Wav.h" && $2 == 13 && $4 == "uninitvar") next
    fail=1
  }
  END {exit fail}
' "$report"

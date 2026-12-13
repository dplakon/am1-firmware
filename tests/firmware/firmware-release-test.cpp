#include "../../FirmwareRelease.h"
#include <cassert>
#include <cstring>

using namespace am1;

static_assert(validFirmwareReleaseVersion("a"));
static_assert(validFirmwareReleaseVersion("0123456789.ABCDEFGHIJ_abcdefgh-z"));
static_assert(!validFirmwareReleaseVersion(""));
static_assert(!validFirmwareReleaseVersion("123456789012345678901234567890123"));
static_assert(!validFirmwareReleaseVersion("r6+1"));
static_assert(!validFirmwareReleaseVersion("r6\0hidden"));
static_assert(!validFirmwareReleaseVersion("ré"));

int main() {
  char line[firmwareBootLineBytes];
  formatFirmwareBootLine(line, firmwareReleaseTarget, "app0", "UNDEFINED");
  assert(strcmp(line, "[BOOT] firmware target=adafruit_feather_esp32s3_4mb_psram version=r6 sequence=1 "
                      "partition=app0 ota_state=UNDEFINED") == 0);
  formatFirmwareBootLine(line, firmwareReleaseTarget, "app1", "PENDING_VERIFY");
  assert(strstr(line, "partition=app1 ota_state=PENDING_VERIFY") != nullptr);
  puts("Firmware release identity and boot line passed");
}

#pragma once
#include "FirmwareImageDigestCheck.h"
#include "FirmwareSignature.h"
#include <mbedtls/sha256.h>

namespace am1firmware {

class MbedTlsFirmwareSha256 {
 public:
  MbedTlsFirmwareSha256() { mbedtls_sha256_init(&context); }
  ~MbedTlsFirmwareSha256() { mbedtls_sha256_free(&context); }
  MbedTlsFirmwareSha256(const MbedTlsFirmwareSha256&) = delete;
  MbedTlsFirmwareSha256& operator=(const MbedTlsFirmwareSha256&) = delete;

  bool start() { return mbedtls_sha256_starts(&context, 0) == 0; }
  bool update(const uint8_t* bytes, size_t length) { return mbedtls_sha256_update(&context, bytes, length) == 0; }
  bool finish(uint8_t (&digest)[32]) { return mbedtls_sha256_finish(&context, digest) == 0; }

 private:
  mbedtls_sha256_context context;
};

using DeviceFirmwareImageDigestCheck = FirmwareImageDigestCheck<MbedTlsFirmwareSha256>;

} // namespace am1firmware

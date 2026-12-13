#pragma once
#include "FirmwareReleaseManifest.h"

namespace am1firmware {

enum class FirmwareImageStatus { InProgress, Matches, LengthMismatch, DigestMismatch, TooLong, CryptoFailure };

template<class Sha256>
class FirmwareImageDigestCheck {
 public:
  explicit FirmwareImageDigestCheck(const FirmwareReleaseManifest& release) : remaining(release.imageLength) {
    std::memcpy(expectedDigest, release.imageSha256, sizeof(expectedDigest));
    if (!hash.start()) status = FirmwareImageStatus::CryptoFailure;
  }

  FirmwareImageDigestCheck(const FirmwareImageDigestCheck&) = delete;
  FirmwareImageDigestCheck& operator=(const FirmwareImageDigestCheck&) = delete;

  FirmwareImageStatus update(const uint8_t* bytes, size_t length) {
    if (status == FirmwareImageStatus::Matches && length) status = FirmwareImageStatus::TooLong;
    if (status != FirmwareImageStatus::InProgress || !length) return status;
    if (length > remaining) return status = FirmwareImageStatus::TooLong;
    if (!bytes || !hash.update(bytes, length)) return status = FirmwareImageStatus::CryptoFailure;
    remaining -= length;
    return status;
  }

  FirmwareImageStatus finish() {
    if (status != FirmwareImageStatus::InProgress) return status;
    if (remaining) return status = FirmwareImageStatus::LengthMismatch;
    uint8_t digest[32];
    if (!hash.finish(digest)) return status = FirmwareImageStatus::CryptoFailure;
    return status = std::memcmp(digest, expectedDigest, sizeof(digest)) == 0
        ? FirmwareImageStatus::Matches : FirmwareImageStatus::DigestMismatch;
  }

 private:
  Sha256 hash;
  uint32_t remaining;
  uint8_t expectedDigest[32];
  FirmwareImageStatus status = FirmwareImageStatus::InProgress;
};

} // namespace am1firmware

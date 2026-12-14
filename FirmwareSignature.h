#pragma once
#include "FirmwareReleaseManifest.h"

namespace am1firmware {

struct TrustedFirmwareSigningKey {
  std::string_view keyId;
  uint8_t publicKeySec1[65];
};

struct TrustedFirmwareSigningKeys {
  const TrustedFirmwareSigningKey* entries;
  size_t count;

  const TrustedFirmwareSigningKey* find(std::string_view keyId) const {
    for (size_t i = 0; i < count; ++i) {
      if (!entries[i].keyId.empty() && entries[i].keyId == keyId) return &entries[i];
    }
    return nullptr;
  }
};

// Provision only public keys, in active and offline-backup order.
inline constexpr TrustedFirmwareSigningKey productionKeySlots[2]{};
inline constexpr TrustedFirmwareSigningKeys productionFirmwareSigningKeys{productionKeySlots, std::size(productionKeySlots)};

inline bool decodeFirmwareSignature(std::string_view hex, uint8_t (&signature)[64]) {
  return detail::decodeLowercaseHex(hex, signature);
}

inline bool decodeFirmwarePublicKey(std::string_view hex, uint8_t (&publicKey)[65]) {
  return detail::decodeLowercaseHex(hex, publicKey) && publicKey[0] == 0x04;
}

inline bool validFirmwareSignatureScalar(const uint8_t* scalar) {
  // Fixed-width, big-endian P-256 scalars must be in [1, group order).
  constexpr uint8_t order[32] = {
    0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xbc,0xe6,0xfa,0xad,0xa7,0x17,0x9e,0x84,0xf3,0xb9,0xca,0xc2,0xfc,0x63,0x25,0x51
  };
  constexpr uint8_t zero[32]{};
  return std::memcmp(scalar, zero, 32) != 0 && std::memcmp(scalar, order, 32) < 0;
}

enum class FirmwareSignatureStatus { CryptoFailure, Verified, UnknownKeyId, MalformedSignature, SignatureMismatch };
using FirmwareSignatureResult = std::variant<FirmwareManifestRejection, FirmwareSignatureStatus>;

// Implemented by mbedTLS on the Box and OpenSSL in the native suite.
FirmwareSignatureStatus verifyP256Sha256(const uint8_t* bytes, size_t length,
                                         const uint8_t (&signature)[64], const uint8_t (&publicKey)[65]);

inline FirmwareSignatureResult verifyFirmwareReleaseSignature(const uint8_t* bytes, size_t length,
    std::string_view signatureHex, TrustedFirmwareSigningKeys trustedKeys = productionFirmwareSigningKeys) {
  const auto parsed = parseFirmwareReleaseManifest(bytes, length);
  if (const auto* error = std::get_if<FirmwareManifestRejection>(&parsed)) return *error;
  const auto* key = trustedKeys.find(std::get<FirmwareReleaseManifest>(parsed).keyId);
  if (!key) return FirmwareSignatureStatus::UnknownKeyId;
  uint8_t signature[64];
  if (!decodeFirmwareSignature(signatureHex, signature) ||
      !validFirmwareSignatureScalar(signature) || !validFirmwareSignatureScalar(signature + 32))
    return FirmwareSignatureStatus::MalformedSignature;
  return verifyP256Sha256(bytes, length, signature, key->publicKeySec1);
}

} // namespace am1firmware

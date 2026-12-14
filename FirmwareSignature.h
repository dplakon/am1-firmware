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
inline constexpr TrustedFirmwareSigningKey productionKeySlots[2]{
  {"am1-a", {
    0x04,
    0xfa, 0x14, 0xed, 0x0a, 0x75, 0x5d, 0xd1, 0x12, 0x3f, 0x02, 0xd9, 0xa0, 0x6d, 0xb6, 0xd9, 0xc2,
    0x5f, 0xb4, 0xae, 0x14, 0x40, 0xef, 0x8d, 0xdf, 0x43, 0x4a, 0x13, 0xa0, 0x7e, 0x86, 0x59, 0x6d,
    0x7e, 0xd2, 0x0c, 0xb8, 0xce, 0xb2, 0xf0, 0xee, 0x65, 0xc5, 0xe8, 0xd2, 0x33, 0xfb, 0x48, 0x22,
    0x37, 0xca, 0xeb, 0xb6, 0x10, 0xc5, 0xfd, 0xb0, 0x5a, 0xd2, 0x75, 0x3d, 0xc7, 0x7e, 0xf6, 0x19
  }},
  {"am1-b", {
    0x04,
    0xb4, 0x34, 0xa2, 0xa6, 0x1f, 0xdc, 0x81, 0x1d, 0x84, 0x33, 0xac, 0x70, 0xc3, 0x87, 0x09, 0x0d,
    0xb3, 0x78, 0xb6, 0xc0, 0x2e, 0xaf, 0x07, 0x06, 0x6e, 0x0b, 0x74, 0x59, 0xaf, 0xdf, 0x4f, 0x30,
    0x43, 0x10, 0x8b, 0xc1, 0xd9, 0x2e, 0xe3, 0xe9, 0xb5, 0x80, 0x98, 0x0f, 0x7c, 0x85, 0xc9, 0xdd,
    0x60, 0xd7, 0x23, 0x6b, 0x1a, 0xfa, 0x23, 0x65, 0x7a, 0x1d, 0x26, 0x58, 0x7b, 0x78, 0x77, 0xfd
  }}
};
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

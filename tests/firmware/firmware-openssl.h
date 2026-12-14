#pragma once
#include "../../FirmwareSignature.h"
// OpenSSL's low-level API accepts raw ECDSA scalars and a caller-owned streaming SHA context.
#define OPENSSL_SUPPRESS_DEPRECATED
#include <openssl/ecdsa.h>
#include <openssl/obj_mac.h>
#include <openssl/sha.h>

namespace am1firmware {

class OpenSslFirmwareSha256 {
 public:
  bool start() { return SHA256_Init(&context) == 1; }
  bool update(const uint8_t* bytes, size_t length) { return SHA256_Update(&context, bytes, length) == 1; }
  bool finish(uint8_t (&digest)[32]) { return SHA256_Final(digest, &context) == 1; }

 private:
  SHA256_CTX context;
};

inline FirmwareSignatureStatus verifyP256Sha256(const uint8_t* bytes, size_t length,
                                                const uint8_t (&signature)[64], const uint8_t (&publicKey)[65]) {
  uint8_t digest[32];
  if (publicKey[0] != 0x04 || !SHA256(bytes, length, digest)) return FirmwareSignatureStatus::CryptoFailure;

  auto status = FirmwareSignatureStatus::CryptoFailure;
  EC_KEY* key = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
  ECDSA_SIG* scalars = ECDSA_SIG_new();
  BIGNUM* r = BN_bin2bn(signature, 32, nullptr);
  BIGNUM* s = BN_bin2bn(signature + 32, 32, nullptr);
  if (key && scalars && r && s && EC_KEY_oct2key(key, publicKey, sizeof(publicKey), nullptr) == 1 &&
      EC_KEY_check_key(key) == 1 && ECDSA_SIG_set0(scalars, r, s) == 1) {
    r = s = nullptr; // ECDSA_SIG now owns both scalars.
    const int verified = ECDSA_do_verify(digest, sizeof(digest), scalars, key);
    if (verified == 1) status = FirmwareSignatureStatus::Verified;
    if (verified == 0) status = FirmwareSignatureStatus::SignatureMismatch;
  }
  BN_free(s);
  BN_free(r);
  ECDSA_SIG_free(scalars);
  EC_KEY_free(key);
  return status;
}

} // namespace am1firmware

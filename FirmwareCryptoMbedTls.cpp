#include "FirmwareCryptoMbedTls.h"
#include <mbedtls/ecdsa.h>

namespace am1firmware {

FirmwareSignatureStatus verifyP256Sha256(const uint8_t* bytes, size_t length,
                                         const uint8_t (&signature)[64], const uint8_t (&publicKey)[65]) {
  uint8_t digest[32];
  if (publicKey[0] != 0x04 || mbedtls_sha256(bytes, length, digest, 0) != 0)
    return FirmwareSignatureStatus::CryptoFailure;

  mbedtls_ecp_group group;
  mbedtls_ecp_point point;
  mbedtls_mpi r, s;
  mbedtls_ecp_group_init(&group);
  mbedtls_ecp_point_init(&point);
  mbedtls_mpi_init(&r);
  mbedtls_mpi_init(&s);

  auto status = FirmwareSignatureStatus::CryptoFailure;
  if (mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
      mbedtls_ecp_point_read_binary(&group, &point, publicKey, sizeof(publicKey)) == 0 &&
      mbedtls_ecp_check_pubkey(&group, &point) == 0 &&
      mbedtls_mpi_read_binary(&r, signature, 32) == 0 &&
      mbedtls_mpi_read_binary(&s, signature + 32, 32) == 0) {
    const int result = mbedtls_ecdsa_verify(&group, digest, sizeof(digest), &point, &r, &s);
    if (result == 0) status = FirmwareSignatureStatus::Verified;
    if (result == MBEDTLS_ERR_ECP_VERIFY_FAILED) status = FirmwareSignatureStatus::SignatureMismatch;
  }

  mbedtls_mpi_free(&s);
  mbedtls_mpi_free(&r);
  mbedtls_ecp_point_free(&point);
  mbedtls_ecp_group_free(&group);
  return status;
}

// Compile the entire streaming adapter for both boards ahead of its download caller.
template class FirmwareImageDigestCheck<MbedTlsFirmwareSha256>;

} // namespace am1firmware

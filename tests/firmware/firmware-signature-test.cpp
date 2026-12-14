#include "../../FirmwareImageDigestCheck.h"
#include "firmware-openssl.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

using namespace am1firmware;
using std::string;
using Status = FirmwareSignatureStatus;
using ImageStatus = FirmwareImageStatus;

string fixtureFile(const string& directory, const char* name) {
  std::ifstream input(directory + "/" + name, std::ios::binary);
  assert(input);
  return {std::istreambuf_iterator<char>(input), {}};
}

const uint8_t* bytes(const string& text) {
  return reinterpret_cast<const uint8_t*>(text.data());
}

void strictHex(const string& signature, const string& publicKey) {
  uint8_t rawSignature[64], point[65];
  assert(decodeFirmwareSignature(signature, rawSignature));
  assert(decodeFirmwarePublicKey(publicKey, point));
  for (const auto& bad : {publicKey.substr(1), publicKey + "0", publicKey + "\n",
                          string("02") + publicKey.substr(2), publicKey.substr(0, 129) + "A"})
    assert(!decodeFirmwarePublicKey(bad, point));
}

void signatures(const string& manifest, const string& signature, const string& publicKey) {
  TrustedFirmwareSigningKey entries[] = {{"another-key", {}}, {"test-only", {}}};
  assert(decodeFirmwarePublicKey(publicKey, entries[1].publicKeySec1));
  const TrustedFirmwareSigningKeys keys{entries, std::size(entries)};
  const auto verify = [&](const string& text, const string& hex) {
    return std::get<Status>(verifyFirmwareReleaseSignature(bytes(text), text.size(), hex, keys));
  };
  assert(verify(manifest, signature) == Status::Verified);
  assert(std::get<Status>(verifyFirmwareReleaseSignature(bytes(manifest), manifest.size(), signature))
         == Status::UnknownKeyId);

  string changed = manifest;
  changed[changed.find("version=") + 8] ^= 1; // One bit, still a valid version.
  assert(verify(changed, signature) == Status::SignatureMismatch);
  changed = signature;
  changed.replace(changed.size() - 2, 2, changed.substr(changed.size() - 2) == "ab" ? "ac" : "ab");
  assert(verify(manifest, changed) == Status::SignatureMismatch);
  changed = manifest;
  changed.replace(changed.find("test-only"), 9, "unknown");
  assert(verify(changed, signature) == Status::UnknownKeyId);

  const string order = "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551";
  for (const auto& bad : {string("A") + signature.substr(1), signature.substr(1), signature + "0",
                          signature + "\n", string(64, '0') + signature.substr(64),
                          signature.substr(0, 64) + string(64, '0'), order + signature.substr(64),
                          signature.substr(0, 64) + string(64, 'f')})
    assert(verify(manifest, bad) == Status::MalformedSignature);

  // P-256's base point is a valid, different public point for the same key_id.
  assert(decodeFirmwarePublicKey("046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                                 "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5",
                                 entries[1].publicKeySec1));
  assert(verify(manifest, signature) == Status::SignatureMismatch);
  std::memset(entries[1].publicKeySec1 + 1, 0, 64); // Off curve.
  assert(verify(manifest, signature) == Status::CryptoFailure);

  const auto malformed = verifyFirmwareReleaseSignature(bytes(manifest), manifest.size() - 1, "", {});
  assert(std::get<FirmwareManifestRejection>(malformed) == FirmwareManifestRejection::InvalidLines);
}

void streaming(const FirmwareReleaseManifest& release) {
  std::vector<uint8_t> image(8193);
  for (size_t i = 0; i < image.size(); ++i) image[i] = static_cast<uint8_t>(i % 251);
  assert(release.imageLength == image.size());
  using Check = FirmwareImageDigestCheck<OpenSslFirmwareSha256>;
  for (size_t chunkSize : {size_t(1), size_t(4096), image.size()}) {
    Check check(release);
    assert(check.update(nullptr, 0) == ImageStatus::InProgress);
    for (size_t offset = 0; offset < image.size(); offset += chunkSize) {
      const auto length = std::min(chunkSize, image.size() - offset);
      assert(check.update(image.data() + offset, length) == ImageStatus::InProgress);
    }
    assert(check.finish() == ImageStatus::Matches);
    assert(check.finish() == ImageStatus::Matches);
    assert(check.update(image.data(), 1) == ImageStatus::TooLong);
    assert(check.finish() == ImageStatus::TooLong);
  }
  Check shortImage(release);
  assert(shortImage.update(image.data(), image.size() - 1) == ImageStatus::InProgress);
  assert(shortImage.finish() == ImageStatus::LengthMismatch);
  assert(shortImage.update(image.data(), 1) == ImageStatus::LengthMismatch);

  Check longImage(release);
  assert(longImage.update(image.data(), image.size()) == ImageStatus::InProgress);
  assert(longImage.update(image.data(), 1) == ImageStatus::TooLong);
  assert(longImage.finish() == ImageStatus::TooLong);
  Check crossing(release);
  assert(crossing.update(image.data(), image.size() - 1) == ImageStatus::InProgress);
  assert(crossing.update(image.data(), 2) == ImageStatus::TooLong);
  Check oversized(release);
  assert(oversized.update(image.data(), SIZE_MAX) == ImageStatus::TooLong);

  Check flipped(release);
  image.back() ^= 1;
  assert(flipped.update(image.data(), image.size()) == ImageStatus::InProgress);
  assert(flipped.finish() == ImageStatus::DigestMismatch);
}

struct FailingSha256 {
  enum Step { Start, Update, Finish };
  static inline Step failAt = Start;
  bool start() { return failAt != Start; }
  bool update(const uint8_t*, size_t) { return failAt != Update; }
  bool finish(uint8_t (&)[32]) { return false; }
};

void hashingFailures(const FirmwareReleaseManifest& release) {
  std::vector<uint8_t> image(release.imageLength);
  for (auto step : {FailingSha256::Start, FailingSha256::Update, FailingSha256::Finish}) {
    FailingSha256::failAt = step;
    FirmwareImageDigestCheck<FailingSha256> check(release);
    const auto result = check.update(image.data(), image.size());
    assert(result == (step == FailingSha256::Finish ? ImageStatus::InProgress : ImageStatus::CryptoFailure));
    assert(check.finish() == ImageStatus::CryptoFailure && check.finish() == ImageStatus::CryptoFailure);
  }
}

int main(int argc, char** argv) {
  assert(argc == 2);
  const auto manifest = fixtureFile(argv[1], "manifest.txt");
  const auto signature = fixtureFile(argv[1], "signature.hex");
  const auto publicKey = fixtureFile(argv[1], "public-key.hex");
  strictHex(signature, publicKey);
  signatures(manifest, signature, publicKey);
  const auto release = std::get<FirmwareReleaseManifest>(parseFirmwareReleaseManifest(bytes(manifest), manifest.size()));
  streaming(release);
  hashingFailures(release);
  std::puts("Firmware crypto: TEST ONLY vector, signature rejections and streaming image checks passed");
}

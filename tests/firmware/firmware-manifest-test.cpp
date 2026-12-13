#include "../../FirmwareReleaseManifest.h"
#include <cassert>
#include <cstdio>
#include <string>

using namespace am1firmware;
using Reason = FirmwareManifestRejection;
using std::string;

constexpr char smallBoard[] = "adafruit_feather_esp32s3_4mb_psram";
constexpr char largeBoard[] = "adafruit_feather_esp32s3_8mb_nopsram";
const string digest = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

string manifest(const string& target = smallBoard, const string& length = "1") {
  return "am1-firmware-manifest-v1\ntarget=" + target + "\nsequence=1\nversion=R1.0_a-b\nlength=" +
      length + "\nsha256=" + digest + "\nkey_id=key-1\n";
}

FirmwareManifestResult parse(const string& text) {
  return parseFirmwareReleaseManifest(reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

string replace(string text, const string& from, const string& to) {
  const size_t index = text.find(from);
  assert(index != string::npos);
  return text.replace(index, from.size(), to);
}

void rejects(const string& text, Reason expected) {
  const auto result = parse(text);
  const auto* error = std::get_if<Reason>(&result);
  if (!error || *error != expected)
    std::fprintf(stderr, "Expected %s, got %s\n", rejectionName(expected), error ? rejectionName(*error) : "accepted");
  assert(error && *error == expected);
}

void validTargetsAndBounds() {
  for (const auto* board : {smallBoard, largeBoard}) {
    const unsigned slotSize = string(board) == smallBoard ? 1966080 : 3342336;
    for (const unsigned length : {1u, slotSize}) {
      const auto release = std::get<FirmwareReleaseManifest>(parse(manifest(board, std::to_string(length))));
      assert(release.target == board && release.imageLength == length && release.sequence == 1);
      assert(string(release.version) == "R1.0_a-b" && string(release.keyId) == "key-1");
      for (size_t i = 0; i < 32; ++i) assert(release.imageSha256[i] == i);
      assert(isNewerFirmwareForBox(release, board, 0));
      assert(!isNewerFirmwareForBox(release, board, 1));
      assert(!isNewerFirmwareForBox(release, board, 2));
      assert(!isNewerFirmwareForBox(release, "other", 0));
    }
    rejects(manifest(board, std::to_string(slotSize + 1)), Reason::InvalidLength);
  }
  auto text = replace(manifest(), "sequence=1", "sequence=2147483647");
  text = replace(text, "R1.0_a-b", string(32, 'z'));
  text = replace(text, "key-1", string(16, '-'));
  const auto release = std::get<FirmwareReleaseManifest>(parse(text));
  assert(release.sequence == 2147483647 && string(release.version) == string(32, 'z'));
  assert(string(release.keyId) == string(16, '-'));
}

void invalidStructure() {
  const auto text = manifest();
  rejects("", Reason::InvalidLines);
  rejects(replace(text, "-v1", "-v2"), Reason::WrongHeader);
  rejects(replace(text, "\n", "\r\n"), Reason::InvalidLines);
  rejects(text.substr(0, text.size() - 1), Reason::InvalidLines);
  rejects(replace(text, "sequence=1\nversion=R1.0_a-b", "version=R1.0_a-b\nsequence=1"), Reason::WrongFields);
  rejects(replace(text, "version=", "sequence="), Reason::WrongFields);
  rejects(replace(text, "key_id=key-1\n", ""), Reason::WrongFields);
  rejects(text + "future=1\n", Reason::WrongFields);
  rejects(text + "key_id=key-1\n", Reason::WrongFields);
  rejects(text + "\n", Reason::WrongFields);
  rejects(replace(text, "target=", "target ="), Reason::WrongFields);
  rejects(replace(text, "key_id=", "Key_id="), Reason::WrongFields);
  rejects(string(512, 'x'), Reason::InvalidLines);
  rejects(string(513, 'x'), Reason::TooLarge);
}

void invalidFields() {
  const auto text = manifest();
  rejects(manifest("unknown"), Reason::UnknownTarget);
  for (auto value : {"", "0", "01", "+1", "-1", " 1", "1 ", "2147483648", "999999999999999999999"})
    rejects(replace(text, "sequence=1", string("sequence=") + value), Reason::InvalidSequence);
  for (auto value : {"", "0", "01", "+1", "-1", "1 "}) rejects(manifest(smallBoard, value), Reason::InvalidLength);
  for (const string& value : {string(), string(33, 'v'), string("a/b"), string("v "), string("a\0b", 3), string("\xff")})
    rejects(replace(text, "R1.0_a-b", value), Reason::InvalidVersion);
  for (const string& value : {digest.substr(1), "F" + digest.substr(1), "g" + digest.substr(1), digest + " "})
    rejects(replace(text, digest, value), Reason::InvalidSha256);
  for (const string& value : {string(), string(17, 'a'), string("UPPER"), string("_"), string("key-1 ")})
    rejects(replace(text, "key-1", value), Reason::InvalidKeyId);
}

int main() {
  validTargetsAndBounds();
  invalidStructure();
  invalidFields();
  std::puts("Firmware release manifest: both targets, ordered fields, byte bounds and running sequence passed");
}

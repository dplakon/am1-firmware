#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string_view>
#include <variant>

namespace am1firmware {

struct FirmwareReleaseManifest {
  std::string_view target; // Points to a recognized target in the table below.
  uint32_t sequence;
  char version[33];
  uint32_t imageLength;
  uint8_t imageSha256[32];
  char keyId[17];
};

enum class FirmwareManifestRejection {
  TooLarge, InvalidLines, WrongHeader, WrongFields, UnknownTarget,
  InvalidSequence, InvalidVersion, InvalidLength, InvalidSha256, InvalidKeyId
};

inline const char* rejectionName(FirmwareManifestRejection reason) {
  using Reason = FirmwareManifestRejection;
  switch (reason) {
    case Reason::TooLarge: return "manifest_too_large";
    case Reason::InvalidLines: return "invalid_lines";
    case Reason::WrongHeader: return "wrong_header";
    case Reason::WrongFields: return "wrong_fields";
    case Reason::UnknownTarget: return "unknown_target";
    case Reason::InvalidSequence: return "invalid_sequence";
    case Reason::InvalidVersion: return "invalid_version";
    case Reason::InvalidLength: return "invalid_length";
    case Reason::InvalidSha256: return "invalid_sha256";
    case Reason::InvalidKeyId: return "invalid_key_id";
  }
  return "unknown_rejection";
}

namespace detail {
struct FirmwareTarget {
  std::string_view name;
  uint32_t slotBytes;
};

inline constexpr FirmwareTarget targets[] = {
  {"adafruit_feather_esp32s3_4mb_psram", 1966080},
  {"adafruit_feather_esp32s3_8mb_nopsram", 3342336}
};

inline const FirmwareTarget* findTarget(std::string_view name) {
  for (const auto& target : targets) {
    if (target.name == name) return &target;
  }
  return nullptr;
}

inline bool decimalDigit(char c) { return c >= '0' && c <= '9'; }
inline bool lowercaseLetter(char c) { return c >= 'a' && c <= 'z'; }
inline bool keyIdCharacter(char c) { return lowercaseLetter(c) || decimalDigit(c) || c == '-'; }
inline bool versionCharacter(char c) {
  return keyIdCharacter(c) || (c >= 'A' && c <= 'Z') || c == '.' || c == '_';
}

inline bool positiveDecimal(std::string_view text, uint32_t maximum, uint32_t& output) {
  if (text.empty() || text.front() == '0') return false;
  uint64_t value = 0;
  for (char c : text) {
    if (!decimalDigit(c)) return false;
    value = value * 10 + (c - '0');
    if (value > maximum) return false;
  }
  output = static_cast<uint32_t>(value);
  return true;
}

template<size_t Capacity, class AllowedCharacter>
bool copyToken(std::string_view text, char (&output)[Capacity], AllowedCharacter allowed) {
  if (text.empty() || text.size() >= Capacity || !std::all_of(text.begin(), text.end(), allowed))
    return false;
  std::memcpy(output, text.data(), text.size());
  output[text.size()] = '\0';
  return true;
}

inline int hexDigit(char c) {
  if (decimalDigit(c)) return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + c - 'a';
  return -1;
}

template<size_t Size>
bool decodeLowercaseHex(std::string_view text, uint8_t (&output)[Size]) {
  if (text.size() != 2 * Size) return false;
  for (size_t i = 0; i < Size; ++i) {
    const int high = hexDigit(text[2 * i]);
    const int low = hexDigit(text[2 * i + 1]);
    if (high < 0 || low < 0) return false;
    output[i] = static_cast<uint8_t>(16 * high + low);
  }
  return true;
}

// Every nonempty remainder ends in LF, checked before the first call.
inline std::string_view takeLine(std::string_view& remaining) {
  if (remaining.empty()) return {};
  const size_t end = remaining.find('\n');
  const auto line = remaining.substr(0, end);
  remaining.remove_prefix(end + 1);
  return line;
}
} // namespace detail

using FirmwareManifestResult = std::variant<FirmwareManifestRejection, FirmwareReleaseManifest>;

inline FirmwareManifestResult parseFirmwareReleaseManifest(const uint8_t* bytes, size_t length) {
  using Reason = FirmwareManifestRejection;
  if (length > 512) return Reason::TooLarge;
  if (!bytes || !length) return Reason::InvalidLines;
  std::string_view remaining(reinterpret_cast<const char*>(bytes), length);
  if (remaining.back() != '\n' || remaining.find('\r') != remaining.npos) return Reason::InvalidLines;
  if (detail::takeLine(remaining) != "am1-firmware-manifest-v1") return Reason::WrongHeader;

  constexpr std::string_view prefixes[] = {"target=", "sequence=", "version=", "length=", "sha256=", "key_id="};
  std::string_view fields[std::size(prefixes)];
  for (size_t i = 0; i < std::size(prefixes); ++i) {
    const auto line = detail::takeLine(remaining);
    if (line.substr(0, prefixes[i].size()) != prefixes[i]) return Reason::WrongFields;
    fields[i] = line.substr(prefixes[i].size());
  }
  if (!remaining.empty()) return Reason::WrongFields;
  const auto& [target, sequence, version, imageLength, digest, keyId] = fields;

  const auto* board = detail::findTarget(target);
  if (!board) return Reason::UnknownTarget;
  FirmwareReleaseManifest release{};
  release.target = board->name;
  if (!detail::positiveDecimal(sequence, INT32_MAX, release.sequence)) return Reason::InvalidSequence;
  if (!detail::copyToken(version, release.version, detail::versionCharacter)) return Reason::InvalidVersion;
  if (!detail::positiveDecimal(imageLength, board->slotBytes, release.imageLength)) return Reason::InvalidLength;
  if (!detail::decodeLowercaseHex(digest, release.imageSha256)) return Reason::InvalidSha256;
  if (!detail::copyToken(keyId, release.keyId, detail::keyIdCharacter)) return Reason::InvalidKeyId;
  return release;
}

inline bool isNewerFirmwareForBox(const FirmwareReleaseManifest& release,
                                  std::string_view runningTarget, uint32_t runningSequence) {
  return release.target == runningTarget && release.sequence > runningSequence;
}

} // namespace am1firmware

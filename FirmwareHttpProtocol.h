#pragma once
#include "AppJson.h"
#include "DeviceRequest.h"
#include "FirmwareReleaseManifest.h"
#include <cstdio>
#include <strings.h>

namespace am1firmware {
constexpr uint32_t firmwareChunkBytes = 256 * 1024;
constexpr size_t manifestEnvelopeCapacity = 1536;

struct FirmwareRange {
  uint32_t first = 0, length = 0, total = 0;
  uint32_t last() const { return first + length - 1; }
};

inline size_t buildFirmwareRequest(char* output, size_t capacity, const char* device, const char* secret,
    const char* requestId, const char* target, uint32_t runningSequence, const char* releaseId, FirmwareRange range) {
  if (!validUUID(device) || !validUUID(requestId) || !am1app::validSecret(secret)) return 0;
  char path[160], rangeHeader[64]{};
  if (range.length) {
    if (!canonicalUuid(releaseId) || range.first >= range.total || range.length > range.total - range.first ||
        range.length > firmwareChunkBytes) return 0;
    snprintf(path, sizeof(path), "/api/device/box/firmware/releases/%s/image", releaseId);
    snprintf(rangeHeader, sizeof(rangeHeader), "Range: bytes=%lu-%lu\r\n",
             (unsigned long)range.first, (unsigned long)range.last());
  } else {
    if (!detail::findTarget(target) || !runningSequence) return 0;
    snprintf(path, sizeof(path), "/api/device/box/firmware/manifest?target=%s&running_sequence=%lu",
             target, (unsigned long)runningSequence);
  }
  const int size = snprintf(output, capacity, "GET %s HTTP/1.1\r\nHost: %s\r\nX-AM1-Device: %s\r\n"
      "Authorization: Bearer %s\r\nX-Request-Id: %s\r\n%sAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
      path, am1app::host, device, secret, requestId, rangeHeader);
  return size > 0 && size_t(size) < capacity ? size_t(size) : 0;
}

struct FirmwareOfferEnvelope {
  char releaseId[37]{}, manifest[513]{}, signature[129]{};
  bool read(am1app::Slice body) {
    using am1app::JsonReader;
    am1app::Field fields[] = {{"firmware_release_id"}, {"manifest"}, {"signature"}};
    return JsonReader(body).fields(fields)
        && JsonReader::ascii(fields[0].value, releaseId, sizeof(releaseId)) && canonicalUuid(releaseId)
        && JsonReader::ascii(fields[1].value, manifest, sizeof(manifest), true)
        && JsonReader::ascii(fields[2].value, signature, sizeof(signature));
  }
};

struct FirmwareResponse {
  unsigned status = 0;
  uint32_t length = 0;
  bool hasLength = false, chunked = false;
};

inline bool equalHeader(std::string_view value, std::string_view expected) {
  return value.size() == expected.size() && !strncasecmp(value.data(), expected.data(), expected.size());
}

inline bool matchesContentRange(std::string_view value, FirmwareRange range) {
  char expected[64];
  snprintf(expected, sizeof(expected), "bytes %lu-%lu/%lu", (unsigned long)range.first,
           (unsigned long)range.last(), (unsigned long)range.total);
  return value == expected;
}

inline bool matchesFirmwareEtag(std::string_view value, const uint8_t (&digest)[32]) {
  uint8_t decoded[32];
  return value.size() == 66 && value.front() == '"' && value.back() == '"'
      && detail::decodeLowercaseHex(value.substr(1, 64), decoded) && !memcmp(decoded, digest, 32);
}

// The caller supplies exactly the bounded header section, including the final CRLF.
inline const char* parseFirmwareHeaders(std::string_view headers, FirmwareRange range,
                                        const uint8_t (&digest)[32], FirmwareResponse& response) {
  response = {};
  const auto lineEnd = headers.find("\r\n");
  const auto status = headers.substr(0, lineEnd);
  uint64_t number;
  if (lineEnd == headers.npos || status.size() < 12 || status.find_first_of("\r\n") != status.npos ||
      (status.substr(0, 9) != "HTTP/1.1 " && status.substr(0, 9) != "HTTP/1.0 ") ||
      (status.size() > 12 && status[12] != ' ') ||
      !am1app::unsignedInteger({status.data()+9, status.data()+12}, 599, number) || number < 100)
    return "invalid_headers";
  response.status = unsigned(number);
  if (number == 401) return "bad_credential";
  if (number == 404) return "release_not_offered";
  if (number == 416) return "range_not_satisfiable";
  if (range.length ? number != 206 : number != 200 && number != 204) return "unexpected_status";

  headers.remove_prefix(lineEnd + 2);
  bool hasRange = false, hasEtag = false, hasType = false;
  while (headers != "\r\n") {
    const auto end = headers.find("\r\n");
    if (end == headers.npos) return "invalid_headers";
    const auto line = headers.substr(0, end);
    headers.remove_prefix(end + 2);
    const auto colon = line.find(':');
    if (!colon || colon == line.npos || line.find_first_of("\r\n") != line.npos) return "invalid_headers";
    const auto name = line.substr(0, colon);
    for (char c : name) if (c <= ' ' || c >= 127) return "invalid_headers";
    auto value = line.substr(colon + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
    if (equalHeader(name, "Content-Length")) {
      if (response.hasLength || !am1app::unsignedInteger({value.data(), value.data()+value.size()}, UINT32_MAX, number))
        return "invalid_content_length";
      response.hasLength = true;
      response.length = uint32_t(number);
    } else if (equalHeader(name, "Transfer-Encoding")) {
      if (response.chunked || !equalHeader(value, "chunked")) return "invalid_transfer_encoding";
      response.chunked = true;
    } else if (equalHeader(name, "Content-Encoding") && !equalHeader(value, "identity")) {
      return "invalid_content_encoding";
    } else if (range.length && equalHeader(name, "Content-Range")) {
      if (hasRange || !matchesContentRange(value, range)) return "content_range_mismatch";
      hasRange = true;
    } else if (range.length && equalHeader(name, "ETag")) {
      if (hasEtag || !matchesFirmwareEtag(value, digest)) return "etag_mismatch";
      hasEtag = true;
    } else if (range.length && equalHeader(name, "Content-Type")) {
      if (hasType || !equalHeader(value, "application/octet-stream")) return "invalid_content_type";
      hasType = true;
    }
  }
  if (response.chunked && (response.hasLength || range.length || response.status == 204))
    return "invalid_transfer_encoding";
  if (range.length) {
    if (!hasRange) return "content_range_mismatch";
    if (!hasEtag) return "etag_mismatch";
    if (!hasType) return "invalid_content_type";
    if (!response.hasLength || response.length != range.length) return "invalid_content_length";
  } else if (response.length > manifestEnvelopeCapacity || (response.status == 204 && response.length))
    return "invalid_content_length";
  return nullptr;
}
} // namespace am1firmware

#pragma once
#include "FirmwareHttpProtocol.h"

namespace am1firmware {
enum class ExchangeResult { Pending, Complete, Interrupted, Rejected };

// One nonblocking transport operation per poll. The sink consumes bytes before
// poll returns. Only the manifest can use HTTP chunked or close-delimited framing.
template<class Transport>
class FirmwareHttp {
  enum class Stage { Idle, Connect, Write, Headers, Body } stage = Stage::Idle;
  enum class Chunk { Size, SizeLF, Data, DataCR, DataLF, FinalCR, FinalLF, Done } chunk = Chunk::Size;
  Transport transport;
  char header[2048]; // Reused for the outgoing request, then wiped before receiving.
  size_t used = 0, sent = 0;
  uint32_t started = 0, progress = 0, received = 0, chunkRemaining = 0;
  unsigned sizeDigits = 0;

  ExchangeResult finish(ExchangeResult result, const char* reason = "") {
    transport.memory.failed(reason);
    cancel();
    error = reason;
    return result;
  }

  template<class Sink>
  const char* chunkedBody(uint8_t* bytes, size_t count, Sink& sink) {
    while (count) {
      if (chunk == Chunk::Data) {
        const auto length = std::min<size_t>(count, chunkRemaining);
        if (const char* reason = sink(bytes, length)) return reason;
        bytes += length;
        count -= length;
        received += length;
        chunkRemaining -= length;
        if (!chunkRemaining) chunk = Chunk::DataCR;
        continue;
      }
      char c = char(*bytes++);
      --count;
      switch (chunk) {
        case Chunk::Size: {
          if (c == '\r' && sizeDigits) { chunk = Chunk::SizeLF; break; }
          const int digit = detail::hexDigit(c >= 'A' && c <= 'F' ? char(c-'A'+'a') : c);
          if (digit < 0 || ++sizeDigits > 8) return "invalid_chunk_encoding";
          chunkRemaining = chunkRemaining * 16 + unsigned(digit);
          if (chunkRemaining > manifestEnvelopeCapacity - received) return "manifest_too_large";
          break;
        }
        case Chunk::SizeLF:
          if (c != '\n') return "invalid_chunk_encoding";
          chunk = chunkRemaining ? Chunk::Data : Chunk::FinalCR;
          break;
        case Chunk::DataCR: case Chunk::FinalCR:
          if (c != '\r') return "invalid_chunk_encoding";
          chunk = chunk == Chunk::DataCR ? Chunk::DataLF : Chunk::FinalLF;
          break;
        case Chunk::DataLF: case Chunk::FinalLF:
          if (c != '\n') return "invalid_chunk_encoding";
          chunk = chunk == Chunk::DataLF ? Chunk::Size : Chunk::Done;
          sizeDigits = 0;
          break;
        default: return "invalid_chunk_encoding";
      }
    }
    return nullptr;
  }

  template<class Sink>
  ExchangeResult consume(uint8_t* bytes, size_t count, FirmwareRange range, const uint8_t (&digest)[32], Sink& sink) {
    while (stage == Stage::Headers && count) {
      if (!*bytes || used == sizeof(header)) return finish(ExchangeResult::Rejected, "invalid_headers");
      header[used++] = char(*bytes++);
      --count;
      if (used < 4 || memcmp(header + used - 4, "\r\n\r\n", 4)) continue;
      const char* reason = parseFirmwareHeaders({header, used}, range, digest, response);
      transport.memory.responseStatus(response.status);
      if (reason) {
        if (response.status >= 500 || response.status == 408 || response.status == 429)
          return finish(ExchangeResult::Interrupted, "server_unavailable");
        return finish(ExchangeResult::Rejected, reason);
      }
      stage = Stage::Body;
    }
    if (stage != Stage::Body) return ExchangeResult::Pending;
    if (response.chunked) {
      if (const char* reason = chunkedBody(bytes, count, sink)) return finish(ExchangeResult::Rejected, reason);
      if (chunk == Chunk::Done) return finish(ExchangeResult::Complete);
    } else {
      const size_t limit = response.status == 204 ? 0 : response.hasLength ? response.length : manifestEnvelopeCapacity;
      if (count > limit - received) return finish(ExchangeResult::Rejected, "invalid_body_length");
      if (count) {
        if (const char* reason = sink(bytes, count)) return finish(ExchangeResult::Rejected, reason);
        received += count;
      }
      if (response.status == 204 || (response.hasLength && received == response.length))
        return finish(ExchangeResult::Complete);
    }
    return ExchangeResult::Pending;
  }

public:
  FirmwareResponse response;
  const char* error = "";
  bool active() const { return stage != Stage::Idle; }
  void cancel() {
    transport.close();
    if (stage == Stage::Write || stage == Stage::Connect) am1app::clearSensitiveBuffer(header);
    stage = Stage::Idle;
  }

  ExchangeResult begin(uint32_t now, const char* device, const char* secret, const char* requestId,
                      const char* target, uint32_t sequence, const char* releaseId, FirmwareRange range) {
    cancel();
    response = {};
    error = "";
    stage = Stage::Connect;
    used = buildFirmwareRequest(header, sizeof(header), device, secret, requestId, target, sequence, releaseId, range);
    if (!used) return finish(ExchangeResult::Rejected, "invalid_request");
    if (!transport.begin(am1app::host, am1app::port, range.length ? "firmware_range" : "firmware_manifest")) return finish(ExchangeResult::Interrupted, "connect_failed");
    started = progress = now;
    received = sent = chunkRemaining = sizeDigits = 0;
    chunk = Chunk::Size;
    return ExchangeResult::Pending;
  }

  template<class Sink>
  ExchangeResult poll(uint32_t now, FirmwareRange range, const uint8_t (&digest)[32], Sink sink) {
    if (now - progress >= 15000 || now - started >= 120000) {
      transport.memory.timedOut();
      return finish(ExchangeResult::Interrupted, "download_timeout");
    }
    if (stage == Stage::Connect) {
      const int result = transport.connect();
      if (result < 0) return finish(ExchangeResult::Interrupted, "connect_failed");
      if (result > 0) { stage = Stage::Write; progress = now; }
    } else if (stage == Stage::Write) {
      const int count = transport.write(header + sent, used - sent);
      if (count < 0 && !Transport::waiting()) return finish(ExchangeResult::Interrupted, "download_failed");
      if (count > 0) { sent += count; progress = now; }
      if (sent == used) {
        transport.memory.requestSent();
        am1app::clearSensitiveBuffer(header);
        used = 0;
        stage = Stage::Headers;
      }
    } else {
      uint8_t block[1024];
      const int count = transport.read(block, sizeof(block));
      if (!count && stage == Stage::Body && !response.hasLength && !response.chunked)
        return finish(ExchangeResult::Complete);
      if (!count || (count < 0 && !Transport::waiting())) return finish(ExchangeResult::Interrupted, "download_failed");
      if (count > 0) { progress = now; return consume(block, size_t(count), range, digest, sink); }
    }
    return ExchangeResult::Pending;
  }
};
} // namespace am1firmware

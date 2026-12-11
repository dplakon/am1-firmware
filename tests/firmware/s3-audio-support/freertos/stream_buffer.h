#pragma once
// Bounded, nonblocking byte FIFO between the capture thread and the SD writer.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <deque>
#include <mutex>

struct FakeStreamBuffer {
  size_t capacity;
  std::deque<uint8_t> bytes{};
  std::mutex mutex{};
};
using StreamBufferHandle_t = FakeStreamBuffer*;
inline size_t allocated = 0; // Live queue capacity in bytes, observed after release.

inline StreamBufferHandle_t xStreamBufferCreate(size_t capacity, int trigger) {
  assert(trigger == 1);
  auto* buffer = new FakeStreamBuffer{capacity};
  allocated += capacity;
  return buffer;
}

inline size_t xStreamBufferSend(StreamBufferHandle_t buffer, const void* data, size_t bytes, int timeout) {
  assert(timeout == 0);
  std::lock_guard<std::mutex> lock(buffer->mutex);
  const size_t accepted = std::min(bytes, buffer->capacity - buffer->bytes.size());
  const auto* first = static_cast<const uint8_t*>(data);
  buffer->bytes.insert(buffer->bytes.end(), first, first + accepted);
  return accepted;
}

inline size_t xStreamBufferReceive(StreamBufferHandle_t buffer, void* data, size_t bytes, int timeout) {
  assert(timeout == 0);
  std::lock_guard<std::mutex> lock(buffer->mutex);
  const size_t received = std::min(bytes, buffer->bytes.size());
  auto end = buffer->bytes.begin() + received;
  std::copy(buffer->bytes.begin(), end, static_cast<uint8_t*>(data));
  buffer->bytes.erase(buffer->bytes.begin(), end);
  return received;
}

inline size_t xStreamBufferBytesAvailable(StreamBufferHandle_t buffer) {
  std::lock_guard<std::mutex> lock(buffer->mutex);
  return buffer->bytes.size();
}

inline void vStreamBufferDelete(StreamBufferHandle_t buffer) {
  allocated -= buffer->capacity;
  delete buffer;
}

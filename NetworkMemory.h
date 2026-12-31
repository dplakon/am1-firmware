#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <esp_heap_caps.h>
#endif

namespace networkMemory {
struct Sample {
  uint32_t milliseconds, freeInternal, largestInternal, minimumInternal, freePsram, loopStack;
};

constexpr bool lowHandshakeHeadroom(uint32_t largestInternal) {
  return largestInternal < 51200;
}

constexpr const char* handshakeFailure(bool lowHeadroom) {
  return lowHeadroom ? "handshake_low_block" : "handshake_failed";
}

constexpr bool periodicSampleDue(uint32_t now, uint32_t previous) {
  return now - previous >= 30000;
}

// Only static, firmware-owned labels. Never retain a request, header or URL.
struct Record {
  Sample sample;
  uint32_t sequence;
  const char *route, *step, *event, *failure;
  int result;
  unsigned polls;
  uint32_t smallestBlock = 0;
};

inline size_t formatRecord(char* output, size_t capacity, const Record& record, unsigned dropped) {
  const auto& memory = record.sample;
  char error[96] = {};
  if (record.result >= 400 && !strcmp(record.step, "response") &&
      (!*record.failure || !strcmp(record.failure,"server_unavailable") || !strcmp(record.failure,"unexpected_status"))) {
    snprintf(error, sizeof(error), "U1.%s.response.http_%d", record.route, record.result);
  } else if (*record.failure) {
    int length = snprintf(error, sizeof(error), "U1.%s.%s.%s", record.route, record.step, record.failure);
    if (length < 0 || size_t(length) >= sizeof(error)) return 0;
  }
  int length = snprintf(output, capacity,
    "{\"event\":\"%s\",\"step\":\"%s\",\"route\":\"%s\",\"sequence\":%u,\"ms\":%u,"
    "\"free_internal\":%u,\"largest_internal\":%u,\"minimum_internal\":%u,"
    "\"smallest_block_in_step\":%u,\"free_psram\":%u,\"loop_stack\":%u,\"result\":%d,\"polls\":%u,\"dropped\":%u,\"error_id\":\"%s\"}\n",
    record.event, record.step, record.route, unsigned(record.sequence), unsigned(memory.milliseconds),
    unsigned(memory.freeInternal), unsigned(memory.largestInternal), unsigned(memory.minimumInternal),
    unsigned(record.polls ? record.smallestBlock : memory.largestInternal), unsigned(memory.freePsram),
    unsigned(memory.loopStack), record.result, record.polls, dropped, error);
  return length > 0 && size_t(length) < capacity ? size_t(length) : 0;
}

// All callers run on the Arduino loop task, never in the lwIP callback.
inline Sample sample() {
#if defined(ARDUINO_ARCH_ESP32)
  constexpr uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  return {millis(), heap_caps_get_free_size(internal), heap_caps_get_largest_free_block(internal),
          heap_caps_get_minimum_free_size(internal), heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
          uxTaskGetStackHighWaterMark(nullptr)};
#else
  return {};
#endif
}

// The Feather's USB CDC FIFO holds just 64 bytes. Drain at most one line
// per drain, in available space only. Never wait on a slow or absent reader.
inline constexpr unsigned queueCapacity = 24;
inline Record queue[queueCapacity];
inline unsigned first = 0, queued = 0, dropped = 0;
inline void enqueue(const Record& record) {
  if (queued == queueCapacity) { ++dropped; return; }
  queue[(first + queued++) % queueCapacity] = record;
}

template<class Port>
inline void drainSerial(Port& port) {
  static char line[448];
  static size_t offset = 0, length = 0;
  if (!queued) return;
  if (!port) {
    dropped += queued;
    queued = length = offset = 0;
    return;
  }
  if (!length) length = formatRecord(line, sizeof(line), queue[first], dropped);
  if (!length) ++dropped;
  while (offset < length) {
    int available = port.availableForWrite();
    if (available <= 0) return;
    size_t count = port.write(reinterpret_cast<const uint8_t*>(line + offset),
                                std::min(size_t(available), length - offset));
    if (!count) return;
    offset += count;
  }
  first = (first + 1) % queueCapacity;
  --queued;
  offset = length = 0;
}

inline uint32_t nextSequence() {
  static uint32_t sequence = 0;
  return ++sequence;
}

inline void service(uint32_t now) {
  static uint32_t previous = 0;
  if (periodicSampleDue(now, previous)) {
    previous = now;
    enqueue({sample(), nextSequence(), "loop", "periodic", "sample", "", 0, 0});
  }
#if defined(ARDUINO_ARCH_ESP32)
  // Two records per successful chunk. Bound work even if the host is fast.
  for (unsigned i = 0; i < 2 && queued; ++i) {
    unsigned previousCount = queued;
    drainSerial(Serial);
    if (previousCount == queued) break;
  }
#endif
}

struct Operation {
  const char* route = nullptr;
  uint32_t sequence = 0;

  void start(const char* name) {
    route = name;
    sequence = nextSequence();
  }
  void record(const char* step, const char* event, const char* failure = "", int result = 0) const {
    enqueue({sample(), sequence, route, step, event, failure, result, 0});
  }
};

class Exchange : public Operation {
  const char* activeStep = nullptr;
  const char* failure = "";
  int status = 0;
  bool lowHeadroom = false;
  unsigned polls = 0;
  uint32_t smallestBlock = 0;
  void observe(const Sample& reading) {
    smallestBlock = std::min(smallestBlock, reading.largestInternal);
  }
public:
  void beginStep(const char* step, Sample before = sample()) {
    activeStep = step;
    polls = 0;
    smallestBlock = before.largestInternal;
    enqueue({before, sequence, route, step, "before", "", 0, 0});
    if (!strcmp(step, "tls")) {
      lowHeadroom = lowHandshakeHeadroom(before.largestInternal);
      if (lowHeadroom) enqueue({before, sequence, route, step, "warning", "low_headroom", 0, 0});
    }
  }
  void endStep(const char* reason = "", int result = 0, Sample after = sample()) {
    if (!activeStep) return;
    observe(after);
    enqueue({after, sequence, route, activeStep, "after", *failure ? failure : reason, result, polls, smallestBlock});
    activeStep = nullptr;
    failure = "";
  }
  void beginExchange(const char* name) {
    start(name);
    status = 0;
    beginStep("setup");
  }
  void beforeHandshakePoll() {
    if (!activeStep) beginStep("tls");
    else observe(sample());
    ++polls;
  }
  void afterHandshakePoll(int result) {
    if (result) endStep(result < 0 ? handshakeFailure(lowHeadroom) : "", result);
    else observe(sample());
  }
  void requestSent(Sample boundary = sample()) {
    endStep("", 0, boundary);
    beginStep("response", boundary);
  }
  void responseStatus(int code) { status = code; }
  void failed(const char* reason) {
    if (activeStep && !*failure) failure = reason;
  }
  void timedOut() {
    if (activeStep) failed(!strcmp(activeStep, "response") ? "read_timeout" :
                           !strcmp(activeStep, "request") ? "write_timeout" : "connect_timeout");
  }
  void beforeClose() {
    const Sample boundary = sample();
    endStep(status ? "" : "cancelled", status, boundary);
    beginStep("close", boundary);
  }
  void transfer(const Sample& before, bool reading, int result, bool waiting) {
    const Sample after = sample();
    // Upload probes can receive a final response before the WAV is sent.
    if (reading && result > 0 && activeStep && !strcmp(activeStep, "request")) requestSent(before);
    observe(before);
    observe(after);
    if (waiting) { ++polls; return; }
    const char* step = reading ? "download" : "write";
    const char* reason = result < 0 ? (reading ? "read_failed" : "write_failed") : "";
    enqueue({before, sequence, route, step, "before", "", 0, 0});
    enqueue({after, sequence, route, step, "after", reason, result, polls + 1, smallestBlock});
    polls = 0;
    smallestBlock = after.largestInternal;
    if (result < 0) failed(reason);
  }
};
} // namespace networkMemory

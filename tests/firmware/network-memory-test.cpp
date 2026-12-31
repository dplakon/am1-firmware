#include <CapturedSerial.h>
#include "../../DeviceTransport.h"
#include <cassert>
#include <string>

using namespace networkMemory;

struct SlowSerial {
  std::string output;
  int available = 0;
  explicit operator bool() const { return true; }
  int availableForWrite() const { return available; }
  size_t write(const uint8_t* bytes, size_t count) {
    assert(count <= size_t(available));
    available -= count;
    output.append(reinterpret_cast<const char*>(bytes), count);
    return count;
  }
};

int main() {
  static_assert(lowHandshakeHeadroom(51199));
  static_assert(!lowHandshakeHeadroom(51200));
  static_assert(!lowHandshakeHeadroom(51201));
  static_assert(!periodicSampleDue(30099, 100));
  static_assert(periodicSampleDue(30100, 100));
  static_assert(periodicSampleDue(29999, UINT32_MAX));
  assert(!strcmp(handshakeFailure(false), "handshake_failed"));
  assert(!strcmp(handshakeFailure(true), "handshake_low_block"));

  Record record{{123, 92000, 51199, 31000, 1234567, 2345}, 42, "group_next", "tls",
                "warning", "low_headroom", 0, 1, 51199};
  char line[448];
  const std::string expected =
    "{\"event\":\"warning\",\"step\":\"tls\",\"route\":\"group_next\",\"sequence\":42,\"ms\":123,"
    "\"free_internal\":92000,\"largest_internal\":51199,\"minimum_internal\":31000,"
    "\"smallest_block_in_step\":51199,\"free_psram\":1234567,\"loop_stack\":2345,\"result\":0,\"polls\":1,\"dropped\":0,"
    "\"error_id\":\"U1.group_next.tls.low_headroom\"}\n";
  assert(formatRecord(line, sizeof(line), record, 0) == expected.size());
  assert(line == expected);
  assert(!formatRecord(line, expected.size(), record, 0));
  enqueue(record);
  SlowSerial port;
  drainSerial(port);
  assert(port.output.empty());
  while (queued) {
    port.available = 64;
    drainSerial(port);
  }
  assert(port.output == expected);
  record.failure = "";
  record.step = "response";
  record.result = 429;
  assert(formatRecord(line, sizeof(line), record, 3));
  assert(strstr(line, "U1.group_next.response.http_429"));
  assert(strstr(line, "\"dropped\":3"));

  // Native samples have zero largest block. One warning per attempt, even
  // when TCP takes multiple polls. An idle read is not a download chunk.
  Exchange exchange;
  exchange.beginExchange("check_in");
  exchange.endStep();
  exchange.beforeHandshakePoll();
  exchange.afterHandshakePoll(0);
  exchange.beforeHandshakePoll();
  exchange.afterHandshakePoll(-1);
  exchange.beforeClose();
  exchange.endStep();
  exchange.beginExchange("health");
  exchange.endStep();
  exchange.beginStep("request");
  exchange.requestSent();
  exchange.transfer({}, true, -1, true);
  exchange.timedOut();
  exchange.beforeClose();
  exchange.endStep();
  while (queued) {
    port.available = 64;
    drainSerial(port);
  }
  assert(port.output.find("U1.check_in.tls.low_headroom") != std::string::npos);
  assert(port.output.find("U1.check_in.tls.low_headroom") == port.output.rfind("U1.check_in.tls.low_headroom"));
  assert(port.output.find("U1.check_in.tls.handshake_low_block") != std::string::npos);
  assert(port.output.find("U1.health.response.read_timeout") != std::string::npos);
  assert(port.output.find("download") == std::string::npos);
  assert(port.output.find("\"polls\":2") != std::string::npos);
  port.output.clear();
  DeviceTransport transport;
  scripted::selectTimeouts = 2;
  assert(transport.begin("private.example", 443, "message_send"));
  assert(!transport.connect() && !transport.connect() && transport.connect() == 1);
  assert(transport.write("private_token", 13) == 13);
  char buffer[32];
  scripted::stall = true;
  assert(transport.read(buffer, sizeof(buffer)) < 0 && DeviceTransport::waiting());
  scripted::stall = false;
  scripted::response = "private_response";
  assert(transport.read(buffer, sizeof(buffer)) == 16);
  transport.memory.responseStatus(401);
  transport.close();
  while (queued) {
    port.available = 64;
    drainSerial(port);
  }
  const char* steps[] = {"setup","dns","tls","request","write","response","download","close"};
  for (auto step : steps) {
    for (auto event : {"before","after"}) {
      const std::string prefix = std::string("{\"event\":\"") + event + "\",\"step\":\"" + step + "\"";
      assert(port.output.find(prefix) != std::string::npos);
      assert(port.output.find(prefix) == port.output.rfind(prefix));
    }
  }
  assert(port.output.find("private") == std::string::npos);
  assert(port.output.find("U1.message_send.response.http_401") != std::string::npos);
  assert(port.output.find("\"polls\":3") != std::string::npos);
  assert(!dropped);
  for (unsigned i = 0; i <= queueCapacity; ++i) enqueue(record);
  assert(dropped == 1);
  puts("Network memory records, thresholds, polling, rollover and bounded output passed");
}

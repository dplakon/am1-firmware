#include <CapturedSerial.h>
#include "../../GroupHistory.h"
#include "../../MessageProtocol.h"
#include "../../FirmwareHttpProtocol.h"
#include "../../WiFiModel.h"
#include <cstdlib>

// Bytes of internal DRAM only. Never credit PSRAM for a TLS allocation.
namespace budget {
constexpr size_t dram = 327680, tlsBlock = 51200;
constexpr size_t loopStack = 8192, systemReserve = 56 * 1024;
constexpr size_t sector = 4096, withheldHeader = 16, allocationAllowance = 16;
constexpr size_t writer = sector + withheldHeader + 2 * allocationAllowance;
constexpr size_t groupSlot = 300, perBlock = 8;
constexpr size_t groups = GroupBook::capacity, contacts = am1::Experience::contactCapacity;
constexpr size_t legacyMessages = am1::Experience::legacyCapacity, historyCache = 4;
constexpr size_t directRows = UINT32_MAX / ContactFormat::size;
constexpr size_t groupRows = UINT32_MAX / GroupFormat::size;
constexpr size_t networks = am1wifi::Model::maxNetworks, inboxTransfers = 1;
constexpr size_t groupHashes = groups * 4, seenGroups = (groups + 7) / 8;
constexpr size_t draftSlots = contacts, userIds = am1app::maxUserIdBytes + 1;
constexpr size_t contactNames = am1app::maxDisplayNameBytes + 1;
constexpr size_t allowlist = sizeof(am1app::Allowlist);
constexpr size_t inboxHeaders = sizeof(am1message::TransferBuffers::response);
constexpr size_t inboxChunk = sizeof(am1message::TransferBuffers::chunk);
constexpr size_t inboxRequest = 512, wavHeader = 44, inboxPaths = 64 + 72;
constexpr size_t appRequest = 1024, appHeaders = 2048, appRead = 512;
constexpr size_t messageIndex = 6 * contacts * sizeof(int32_t);
constexpr size_t contactFile = 49 + contacts * (userIds + contactNames) + 4;
constexpr size_t checkpoints = 2 * (am1store::bufferSize + 16);
constexpr size_t catalogIO = 2 * (ContactFormat::workspace + GroupFormat::workspace);
constexpr size_t snapshot = am1app::kSnapshotBytes + 1;
constexpr size_t transfer = sizeof(am1message::TransferBuffers);
constexpr size_t otaHeader = 2048, otaRead = 1024, manifest = am1firmware::manifestEnvelopeCapacity;
constexpr size_t offer = sizeof(am1firmware::FirmwareOfferEnvelope);
static_assert(contacts == am1app::maxAllowlistEntries && am1app::maxAllowlistedBoxIds == 16);
static_assert(groups % perBlock == 0 && networks == 16 && legacyMessages == 24);
static_assert(groupHashes + seenGroups <= 848 && draftSlots == 16);
static_assert(inboxHeaders + inboxChunk == transfer && transfer + snapshot <= 14616);
static_assert(inboxRequest + wavHeader + inboxPaths <= 996);
static_assert(appRequest + appHeaders + allowlist <= 9192 && appRead <= loopStack);
static_assert(transfer == 6144 && snapshot == 8193 && otaRead <= loopStack);

// ESP32-S3 ELF sizes, including padding and nested arrays. Check these
// against both linked images, never against pointer-heavy desktop mocks.
struct Object { const char* symbol; size_t bytes; };
constexpr Object fixed[] = {
  {"device",4656}, {"screenDevice",4656}, {"previousDraft",100},
  {"storage",18600}, {"groupHistory",2272}, {"groups",848}, {"contacts",1508},
  {"links",14616}, {"inbox",996}, {"groupService",440}, {"uploader",1284},
  {"appLink",9192}, {"firmwareTrial",152}, {"firmwareUpdater",5008},
  {"wifi",1164}, {"screenWiFi",932}, {"screenNetwork",32}, {"screenLink",88},
  {"canvas",5168}, {"recorder",6016}, {"player",6288}, {"alertSound",1064},
  {"contactUI",120}, {"identity",44}, {"tft",80}, {"encoder",20},
  {"ui",12}, {"wifiUI",12}, {"appLinkUI",12}, {"networkPrompt",8}, {"alerts",20}
};
constexpr size_t fixedBytes() {
  size_t total = contactFile;
  for (auto object : fixed) total += object.bytes;
  return total;
}
struct Counts { size_t groupHighWater, contacts, legacy, direct, history, inbox; };
constexpr Counts maximum{groups, contacts, legacyMessages, directRows, groupRows, inboxTransfers};
constexpr size_t groupHeap(size_t highWater) {
  return (highWater + perBlock - 1) / perBlock * (groupSlot * perBlock + allocationAllowance);
}
// Fixed arrays cost their full capacity even when empty. Arbitrarily many
// history rows stay on SD. Both four-entry caches are inside the ELF objects.
constexpr size_t resident(size_t linkedStatic, Counts n) {
  if (n.groupHighWater > groups || n.contacts > contacts || n.legacy > legacyMessages ||
      n.direct > directRows || n.history > groupRows || n.inbox > inboxTransfers) return SIZE_MAX;
  return linkedStatic + loopStack + systemReserve + groupHeap(n.groupHighWater);
}
constexpr size_t otaPeak(size_t linkedStatic, Counts n) {
  const auto bytes = resident(linkedStatic, n);
  return bytes == SIZE_MAX ? SIZE_MAX : bytes + tlsBlock + writer;
}
// The aggregate budget is necessary but fragmented heaps can still fail.
constexpr bool fitsTls(size_t linkedStatic, Counts n, size_t largestBlock) {
  return resident(linkedStatic, n) <= dram - tlsBlock && largestBlock >= tlsBlock;
}
static_assert(!fitsTls(0, {}, tlsBlock - 1));
static_assert(fitsTls(0, {}, tlsBlock));
struct Board { const char* target; size_t r14, expectedShortfall; };
constexpr Board boards[] = {
  {"adafruit_feather_esp32s3_4mb_psram",170464,3344},
  {"adafruit_feather_esp32s3_8mb_nopsram",170380,3260}
};
constexpr size_t margin = 1024;
static_assert(groupHeap(1) == groupHeap(8) && groupHeap(9) == 2 * groupHeap(8));
static_assert(resident(0,{}) == resident(0,{0,contacts,legacyMessages,directRows,groupRows,1}));
static_assert(resident(0,{groups+1}) == SIZE_MAX);
static_assert(messageIndex + checkpoints + catalogIO < 18600 && historyCache == 4);
static_assert(otaHeader + manifest + offer < 5008);
}

int main(int argc, char** argv) {
  using namespace budget;
  const bool strict = argc == 2 && !strcmp(argv[1], "--require-ota");
  if (argc == 3) {
    for (auto board : boards) if (!strcmp(argv[1], board.target)) {
      const auto linked = size_t(strtoul(argv[2], nullptr, 10));
      const auto peak = otaPeak(linked, maximum);
      fprintf(stderr, "RAM03 linked OTA peak %zu vs %zu bytes at capacity\n", peak, dram);
      printf("%zu\n", board.r14 + margin);
      for (auto object : fixed) printf("%s %zu\n", object.symbol, object.bytes);
      return 0;
    }
    return 1;
  }
  for (auto board : boards) {
    const auto limit = board.r14 + margin;
    assert(fixedBytes() <= board.r14);
    assert(fitsTls(limit, maximum, tlsBlock) && "RAM02 no room for one TLS block");
    assert(otaPeak(limit, {}) <= dram && "RAM03 updater cannot start even with no groups");
    const auto peak = otaPeak(limit, maximum);
    if (strict && peak > dram) {
      fprintf(stderr, "RAM03 %s cannot start OTA at capacity (%zu > %zu)\n", board.target, peak, dram);
      return 1;
    }
    // Strict XFAIL. A larger deficit or an unexpected pass requires review.
    if (peak <= dram || peak - dram != board.expectedShortfall) {
      fprintf(stderr, "RAM03 %s OTA peak changed: %zu vs %zu available\n",board.target,peak,dram);
      return 1;
    }
    fprintf(stderr, "XFAIL RAM03 %s at %zu groups: OTA needs %zu, budget %zu, short %zu bytes. "
            "See docs/firmware-safety-gates.md#decisions-for-lara\n",
            board.target, groups, peak, dram, peak-dram);
  }
}

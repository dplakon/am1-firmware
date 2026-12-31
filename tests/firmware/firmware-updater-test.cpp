#include <CapturedSerial.h>
#include "../../DeviceTransport.h"
#include "../../FirmwareUpdater.h"
#include "../../AppLink.h"
#include "../../FirmwareUpdateStore.h"
#include "../../FirmwareTrialRuntime.h"
#include "firmware-openssl.h"
#include <fstream>
#include <functional>
#include <string>
#include <vector>

using namespace am1firmware;
using State = InstallerState;
using std::string;
constexpr char target[] = "adafruit_feather_esp32s3_4mb_psram";
constexpr char box[] = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
constexpr char releaseId[] = "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
const string secret(64, 'a');
const am1::RunningFirmwareRelease running{"adafruit_feather_esp32s3_4mb_psram", 1, 1966080};

string fixtureFile(const char* directory, const char* name) {
  std::ifstream file(string(directory) + "/" + name, std::ios::binary);
  assert(file);
  return {std::istreambuf_iterator<char>(file), {}};
}

struct Fixture {
  string manifest, signature, image, digest;
  TrustedFirmwareSigningKey key;
  Fixture(string manifest, string signature, const string& point, const char* id)
      : manifest(manifest), signature(signature), key{id, {}} {
    assert(decodeFirmwarePublicKey(point, key.publicKeySec1));
    const auto release = std::get<FirmwareReleaseManifest>(parseFirmwareReleaseManifest(
        reinterpret_cast<const uint8_t*>(manifest.data()), manifest.size()));
    for (uint32_t i = 0; i < release.imageLength; ++i) image += char(i % 251);
    digest = manifest.substr(manifest.find("sha256=") + 7, 64);
  }
  string envelope() const {
    string escaped;
    for (char c : manifest) { if (c == '\n') escaped += "\\n"; else escaped += c; }
    return "{\"signature\":\"" + signature + "\",\"firmware_release_id\":\"" + releaseId + "\",\"manifest\":\"" + escaped + "\"}";
  }
  string rangeReply(unsigned chunk) const {
    const size_t first = size_t(chunk) * firmwareChunkBytes;
    const size_t length = std::min<size_t>(image.size() - first, firmwareChunkBytes);
    return "HTTP/1.1 206 Partial Content\r\nContent-Length: " + std::to_string(length)
        + "\r\nContent-Type: application/octet-stream\r\nContent-Range: bytes " + std::to_string(first)
        + "-" + std::to_string(first + length - 1) + "/" + std::to_string(image.size())
        + "\r\nETag: \"" + digest + "\"\r\n\r\n" + image.substr(first, length);
  }
};

// Also exercise F5's real NVS record, encoding and readback in the host Preferences mock.
struct Store : am1::FirmwareUpdateStore {
  enum class Fault { None, Write, Readback } trialFault = Fault::None;
  Store() : FirmwareUpdateStore(false) {}
  bool recordTrialAboutToStart(uint32_t sequence) {
    assert(record().updateState == am1::UpdateState::Verifying);
    Preferences::writeOK = trialFault != Fault::Write;
    Preferences::corruptBlobReadBack = trialFault == Fault::Readback;
    const bool recorded = FirmwareUpdateStore::recordTrialAboutToStart(sequence);
    Preferences::writeOK = true;
    Preferences::corruptBlobReadBack = false;
    return recorded;
  }
};
struct Device {
  Store& store;
  string flash, outcome;
  std::function<void(string, unsigned)> onRequest;
  unsigned requests = 0, starts = 0, switches = 0, aborts = 0;
  size_t failWriteAt = SIZE_MAX;
  bool open = false, canSwitch = true;
  double randomUnit() { return 0.5; }
  void newRequestId(char (&id)[37]) {
    snprintf(id, sizeof(id), "cccccccc-cccc-4ccc-8ccc-%012u", ++requests);
  }
  bool begin(uint32_t) {
    assert(!open && store.record().updateState == am1::UpdateState::Downloading);
    open = true; ++starts; flash.clear();
    return true;
  }
  bool write(uint8_t* bytes, size_t length) {
    assert(open && length <= 1024 && store.record().updateState == am1::UpdateState::Downloading);
    if (flash.size() + length > failWriteAt) return false;
    flash.append(reinterpret_cast<char*>(bytes), length);
    return true;
  }
  void abort() { ++aborts; open = false; }
  bool selectBootPartition() {
    assert(open && store.record().trialSequence && store.record().updateState == am1::UpdateState::TrialBoot);
    ++switches;
    open = !canSwitch;
    return canSwitch;
  }
  void log(const char*, const char* id, const char* release, uint32_t, unsigned chunk, const char* reason) {
    assert(!id[0] || validUUID(id));
    assert(!release[0] || canonicalUuid(release));
    outcome = reason;
    if (outcome == "manifest_requested" || outcome == "range_requested") onRequest(outcome, chunk);
  }
};

struct Run {
  Fixture fixture;
  Store store;
  Device device{store};
  FirmwareUpdater<DeviceTransport, OpenSslFirmwareSha256, Store, Device> updater;
  uint32_t now = 0;
  am1::BoxActivity activity;
  bool network = true, connectionAvailable = true;
  std::function<void(string&, unsigned)> changeImageResponse;
  string manifestResponse;
  Run(const Fixture& original, am1::RunningFirmwareRelease boxRelease = running, bool production = false, bool afterReset = false)
    : fixture(original), updater(store, device, boxRelease,
          production ? productionFirmwareSigningKeys : TrustedFirmwareSigningKeys{&fixture.key, 1}) {
    assert(scripted::open == 0);
    scripted::requests.clear();
    scripted::hosts.clear();
    scripted::stall = false;
    if (!afterReset) Preferences::namespaces.clear();
    store.load();
    const string body = fixture.envelope();
    manifestResponse = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    device.onRequest = [&](string reason, unsigned chunk) {
      if (reason == "manifest_requested") scripted::response = manifestResponse;
      else {
        scripted::response = fixture.rangeReply(chunk);
        if (changeImageResponse) changeImageResponse(scripted::response, chunk);
      }
    };
    updater.begin(now);
    now = 120000;
  }
  void tick() { updater.service(now++, activity, network, connectionAvailable, box, secret.c_str()); }
  void until(State expected) {
    for (unsigned i = 0; i < 20000 && updater.currentState() != expected; ++i) tick();
    assert(updater.currentState() == expected);
  }
  void failed(const char* reason, unsigned expectedSwitches = 0) {
    until(State::Failed);
    am1::FirmwareUpdateStore reloaded;
    reloaded.load();
    assert(reloaded.record().updateState == am1::UpdateState::Failed);
    assert(device.outcome == reason && string(reloaded.record().lastUpdateError) == reason);
    assert(device.switches == expectedSwitches && !scripted::open && !device.open);
  }
  void installed() {
    until(State::ReadyToReboot);
    assert(!scripted::open && !device.open && device.switches == 1 && device.starts == 1);
    assert(device.flash == fixture.image);
    assert(store.record().updateState == am1::UpdateState::TrialBoot);
  }
};

void scheduleAndHappyPath(const Fixture& fixture) {
  {
    Run run(fixture);
    run.manifestResponse = "HTTP/1.1 204 No Content\r\n\r\n";
    --run.now;
    run.tick();
    assert(!run.device.requests);
    run.activity.exportingOverUsb = true;
    run.tick();
    assert(!run.device.requests);
    run.activity = {};
    run.tick();
    run.until(State::Idle);
    assert(run.device.outcome == "no_release_offered" && !run.device.starts);
    const uint32_t next = run.now - 1 + 6 * 60 * 60000;
    run.now = next - 1;
    run.tick();
    assert(run.device.requests == 1);
    run.tick();
    run.until(State::Idle);
    assert(run.device.requests == 2);
  }
  for (unsigned mode : {0, 1, 2}) {
    Run run(fixture);
    const auto body = fixture.envelope();
    if (mode == 1) run.manifestResponse = "HTTP/1.0 200 OK\r\n\r\n" + body;
    if (mode == 2) {
      char remainder[16];
      snprintf(remainder, sizeof(remainder), "%zx", body.size() - 8);
      run.manifestResponse = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n8\r\n"
          + body.substr(0, 8) + "\r\n" + remainder + "\r\n" + body.substr(8) + "\r\n0\r\n\r\n";
    }
    run.until(State::Verifying);
    assert(run.device.switches == 0);
    run.activity.recording = true;
    run.tick();
    assert(run.updater.currentState() == State::Deferred && !run.device.switches);
    run.activity = {};
    run.installed();
    assert(scripted::requests.size() == 2);
    assert(scripted::requests[0].find("GET /api/device/box/firmware/manifest?target=" + string(target) + "&running_sequence=1 HTTP/1.1\r\n") == 0);
    assert(scripted::requests[1].find("GET /api/device/box/firmware/releases/" + string(releaseId) + "/image HTTP/1.1\r\n") == 0);
    for (unsigned i = 0; i < 2; ++i) {
      const auto& request = scripted::requests[i];
      assert(scripted::hosts[i] == am1app::host);
      assert(request.find("\r\nHost: " + string(am1app::host) + "\r\n") != string::npos);
      assert(request.find("\r\nAuthorization: Bearer " + secret + "\r\n") != string::npos);
      assert(request.find("\r\nX-AM1-Device: " + string(box) + "\r\n") != string::npos);
      assert(request.find("\r\nX-Request-Id: cccccccc-cccc-4ccc-8ccc-00000000000" + std::to_string(i+1) + "\r\n") != string::npos);
    }
  }
}

void protocolBounds(const Fixture& fixture) {
  const auto parsed = std::get<FirmwareReleaseManifest>(parseFirmwareReleaseManifest(
      reinterpret_cast<const uint8_t*>(fixture.manifest.data()), fixture.manifest.size()));
  const FirmwareRange range{0, parsed.imageLength, parsed.imageLength};
  string headers = fixture.rangeReply(0);
  headers.resize(headers.find("\r\n\r\n") + 4);
  FirmwareResponse response;
  auto parse = [&](const string& text) { return parseFirmwareHeaders(text, range, parsed.imageSha256, response); };
  assert(!parse(headers));
  for (const string& extra : {"Content-Length: 8193", "Content-Encoding: gzip", "Transfer-Encoding: chunked",
                              "Content-Range: bytes 0-8192/8193", "ETag: weak", "bad field: no"}) {
    string ambiguous = headers;
    ambiguous.insert(ambiguous.size()-2, extra + "\r\n");
    assert(parse(ambiguous));
  }
  for (const string& status : {"HTTP/1.X 206", "HTTP/1.1 x06", "HTTP/1.1 2060", "HTTP/1.1 200 OK"}) {
    string malformed = headers;
    malformed.replace(0, malformed.find("\r\n"), status);
    assert(parse(malformed));
  }
  assert(!matchesContentRange("bytes 0-8192/9999", range));
  assert(!matchesContentRange("bytes 1-8193/8193", range));
  assert(!matchesFirmwareEtag("W/\"" + fixture.digest + "\"", parsed.imageSha256));
  char output[512];
  auto build = [&](size_t capacity, const char* id, FirmwareRange request) {
    return buildFirmwareRequest(output, capacity, box, secret.c_str(), box, target, 1, id, request);
  };
  assert(!build(20, releaseId, range));
  assert(!build(sizeof(output), "../other", range));
  assert(!build(sizeof(output), releaseId, {0, firmwareChunkBytes+1, firmwareChunkBytes+1}));
  assert(!build(sizeof(output), releaseId, {UINT32_MAX-1, 5, UINT32_MAX}));
  assert(build(sizeof(output), releaseId, range));
  for (const string& framing : {"Transfer-Encoding: chunked\r\n\r\nzzz\r\n", "Content-Length: 1537\r\n\r\n",
                                "Transfer-Encoding: chunked\r\nContent-Length: 1\r\n\r\n"}) {
    Run run(fixture);
    run.manifestResponse = "HTTP/1.1 200 OK\r\n" + framing;
    run.until(State::Failed);
    assert(!run.device.starts && !run.device.switches);
  }
  {
    Run run(fixture);
    run.manifestResponse = "HTTP/1.1 200 OK\r\nX-Fill: " + string(2048, 'x') + "\r\n\r\n";
    run.failed("invalid_headers");
  }
}

void rejectedOffers(const Fixture& fixture) {
  {
    Run run(fixture, running, true);
    run.failed("unknown_signing_key");
    assert(!run.device.starts && scripted::requests.size() == 1);
  }
  {
    Run run(fixture);
    run.manifestResponse[run.manifestResponse.find(fixture.signature)] ^= 1;
    run.failed("manifest_signature_invalid");
    assert(!run.device.starts);
  }
  for (unsigned version : {17u, 18u}) {
    auto installed = running;
    installed.sequence = version;
    Run run(fixture, installed);
    run.failed("already_running_this_or_newer");
    assert(!run.device.starts);
  }
  {
    auto other = running;
    strcpy(other.target, "adafruit_feather_esp32s3_8mb_nopsram");
    Run run(fixture, other);
    run.failed("offered_for_other_target");
    assert(!run.device.starts);
  }
  {
    auto small = running;
    small.applicationSlotBytes = fixture.image.size() - 1;
    Run run(fixture, small);
    run.failed("image_larger_than_slot");
    assert(!run.device.starts);
  }
  {
    Run run(fixture);
    run.manifestResponse = "HTTP/1.1 401 Unauthorized\r\n\r\n";
    run.failed("bad_credential");
    assert(!run.device.starts);
  }
}

void trialRecord(const Fixture& fixture) {
  for (unsigned count : {2, 3}) {
    Run run(fixture);
    am1::FirmwareUpdateRecord record;
    record.offlineFailureSequence = 17;
    record.offlineFailureCount = count;
    run.store.applyBootRecord(record, 17, "fixture");
    if (count == 2) {
      run.installed();
      assert(run.store.record().offlineFailureCount == 2);
    } else {
      run.failed("withheld_after_failed_trial_boot");
      assert(run.device.starts == 0 && scripted::requests.size() == 1);
    }
  }
  for (auto fault : {Store::Fault::Write, Store::Fault::Readback}) {
    Run run(fixture);
    run.store.trialFault = fault;
    run.failed("trial_record_failed");
    assert(run.device.aborts == 1);
  }
  {
    Run run(fixture);
    run.device.canSwitch = false;
    run.failed("boot_partition_failed", 1);
    assert(!run.store.record().trialSequence);
  }
}

void rejectedImages(const Fixture& fixture) {
  for (const auto& error : {std::pair{401, "bad_credential"}, {404, "release_not_offered"},
                                       {416, "range_not_satisfiable"}}) {
    Run run(fixture);
    run.changeImageResponse = [&](string& response, unsigned) {
      response = "HTTP/1.1 " + std::to_string(error.first) + " Error\r\n\r\n";
    };
    run.failed(error.second);
    assert(run.device.flash.empty() && run.device.aborts == 1);
  }
  {
    Run run(fixture);
    run.changeImageResponse = [](string& response, unsigned) { response[response.find("bytes 0-")+6] = '1'; };
    run.failed("content_range_mismatch");
    assert(run.device.flash.empty());
  }
  {
    Run run(fixture);
    run.changeImageResponse = [](string& response, unsigned) { response.back() ^= 1; };
    run.failed("image_digest_mismatch");
  }
}

void interruptedRanges(const Fixture& fixture) {
  Run run(fixture);
  unsigned requestsForSecond = 0;
  run.changeImageResponse = [&](string& response, unsigned chunk) {
    if (chunk == 1 && ++requestsForSecond <= 2) {
      response.resize(response.find("\r\n\r\n") + 4 + (requestsForSecond == 1 ? 3421 : 1700));
    }
  };
  for (unsigned attempt : {1u, 2u}) {
    run.until(State::WaitingToRetry);
    assert(!scripted::open && run.device.flash == fixture.image.substr(0, firmwareChunkBytes + 3421));
    assert(run.store.record().updateState == am1::UpdateState::Failed);
    const uint32_t retryAt = run.now - 1 + am1::firmwareUpdateRetryDelayMilliseconds(attempt);
    run.now = retryAt - 1;
    run.tick();
    assert(!scripted::open);
    run.tick();
    assert(scripted::open && run.updater.currentState() == State::Downloading);
  }
  while (run.device.flash.size() < firmwareChunkBytes + 6000) run.tick();
  run.activity.playingAudio = true;
  run.tick();
  assert(run.updater.currentState() == State::Deferred && !scripted::open && run.device.open);
  const auto partial = run.device.flash;
  for (int i = 0; i < 100; ++i) run.tick();
  assert(run.device.flash == partial);
  run.activity = {};
  run.installed();
  assert(run.device.aborts == 0 && scripted::requests.size() == 7);
  assert(scripted::requests[1].find("\r\nRange: bytes=0-262143\r\n") != string::npos);
  for (unsigned i = 2; i <= 5; ++i)
    assert(scripted::requests[i].find("\r\nRange: bytes=262144-524287\r\n") != string::npos);
  assert(scripted::requests[6].find("\r\nRange: bytes=524288-524304\r\n") != string::npos);
}

void changedEtag(const Fixture& fixture) {
  Run run(fixture);
  run.changeImageResponse = [&](string& response, unsigned chunk) {
    if (chunk == 1) response[response.find(fixture.digest)] ^= 1;
  };
  run.failed("etag_mismatch");
  assert(run.device.flash.size() == firmwareChunkBytes && run.device.aborts == 1);
}

void networkAndReset(const Fixture& fixture) {
  {
    Run run(fixture);
    run.connectionAvailable = false;
    for (int i = 0; i < 10; ++i) run.tick();
    assert(run.device.requests == 0);
    run.connectionAvailable = true;
    run.tick();
    run.now += 15000;
    run.tick();
    assert(run.updater.currentState() == State::WaitingToRetry && run.device.outcome == "download_timeout");
    run.now += am1::firmwareUpdateRetryDelayMilliseconds(1);
    run.until(State::Downloading);
    while (run.device.flash.size() < 1000) run.tick();
    run.network = false;
    run.tick();
    assert(run.updater.currentState() == State::WaitingToRetry && run.device.outcome == "connection_lost");
    assert(!scripted::open && run.device.open && run.device.switches == 0);
    run.network = true;
    run.tick();
    assert(!scripted::open);
    run.now += am1::firmwareUpdateRetryDelayMilliseconds(1);
    run.tick();
    assert(scripted::open);
    // Losing power discards the live writer and SHA state. Only NVS survives.
  }
  Run reboot(fixture, running, false, true);
  assert(reboot.store.record().updateState == am1::UpdateState::Failed);
  assert(string(reboot.store.record().lastUpdateError) == "download_interrupted");
  reboot.installed();
  assert(scripted::requests[1].find("Range: bytes=0-8192\r\n") != string::npos);
}

void updateDuringCheckInFailures(const Fixture& fixture, bool timeout) {
  Run run(fixture);
  am1app::AppCredentials credentials;
  am1app::PickupRecord pending{};
  bool erase = false;
  const char* chip = "000000000001";
  assert(credentials.begin(chip, pending, erase) == am1app::Credential::Missing);
  assert(credentials.savePickup(secret.c_str()));
  LinkScheduler links;
  am1app::AppLink app(links, run.store.record());
  app.begin(chip, box, false);

  // Mirror the idle, online loop's connection handoff and credential gate.
  auto tick = [&] {
    if (!run.updater.ownsConnection()) {
      scripted::stall = timeout;
      scripted::response = "HTTP/1.1 404 Missing\r\nContent-Length: 0\r\n\r\n";
      app.service(run.now, am1app::kValidClock + run.now/1000, true, false, false);
      scripted::stall = false;
    }
    run.updater.service(run.now++, run.activity, true, !app.busy(), box, app.messageCredential());
    assert(scripted::open <= 1);
  };
  auto expectManifest = [&](uint32_t due) {
    const unsigned before = run.device.requests;
    const auto logs = Serial.lines.size();
    run.now = due - 1000;
    while (run.now < due) tick();
    assert(run.device.requests == before && app.busy() == timeout);
    tick();
    if (timeout) {
      assert(app.busy() && run.device.requests == before);
      while (app.busy() && run.now < due + 15000) tick();
    }
    assert(!app.busy() && run.device.requests == before + 1);
    assert(run.device.outcome == "manifest_requested");
    assert(Serial.lines.substr(logs).find(timeout ? "app_timeout" : "CHECKIN_ROUTE_MISSING") != string::npos);
  };

  const string offer = run.manifestResponse;
  run.manifestResponse = "HTTP/1.1 204 No Content\r\n\r\n";
  expectManifest(120000);
  for (int i = 0; i < 1000 && run.updater.currentState() != State::Idle; ++i) tick();
  assert(run.device.outcome == "no_release_offered");
  run.manifestResponse = offer;
  expectManifest(run.now - 1 + 6 * 60 * 60000);
  const auto logs = Serial.lines.size();
  const auto deadline = run.now + 90000;
  while (run.now < deadline && run.updater.currentState() != State::ReadyToReboot) tick();
  assert((Serial.lines.substr(logs).find("app_timeout") != string::npos) == timeout);
  assert(run.updater.currentState() == State::ReadyToReboot);
  assert(run.device.requests == 5 && run.device.starts == 1 && run.device.switches == 1);
  assert(run.device.flash == fixture.image && run.store.record().updateState == am1::UpdateState::TrialBoot);
}

unsigned confirmations, rollbacks;
esp_err_t esp_ota_mark_app_valid_cancel_rollback() { ++confirmations; return ESP_OK; }
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot() { ++rollbacks; return -1; }

// Carry the actual install record through the simulated boot boundary.
void bootInstalledImage(const Fixture& fixture, bool healthy) {
  confirmations = rollbacks = 0;
  uint32_t sequence;
  {
    Run run(fixture);
    run.installed();
    sequence = run.store.record().trialSequence;
    assert(sequence > running.sequence);
  }
  am1::FirmwareTrialRuntime trial(sequence);
  trial.begin(am1::RunningImageState::PendingVerification, false);
  using Evidence = am1::TrialSyncEvidence;
  trial.service(10, true, {healthy ? Evidence::Succeeded : Evidence::ServerRejected, box}, false, false);
  assert(!rollbacks && confirmations == unsigned(healthy));
  trial.service(am1::trialWindowMilliseconds, true, {}, false, false);
  assert(rollbacks == unsigned(!healthy) && confirmations == unsigned(healthy));
  am1::FirmwareTrialRuntime next(healthy ? sequence : running.sequence);
  next.begin(am1::RunningImageState::Valid, !healthy);
  const auto& saved = next.updates.record();
  assert(!saved.trialSequence && !next.pendingVerification());
  assert(saved.updateState == (healthy ? am1::UpdateState::Idle : am1::UpdateState::RolledBack));
  assert(am1::isReleaseSequenceBlocked(saved, sequence) == !healthy);
}

enum class ManifestReply { NoOffer, SignedOffer, BadSignature, Unauthorized, Timeout };

void trialDuringCheckInFailure(const Fixture& fixture, unsigned checkInStatus, ManifestReply reply) {
  Run run(fixture);
  confirmations = rollbacks = 0;
  am1::FirmwareTrialRuntime trial(running.sequence);
  trial.begin(am1::RunningImageState::PendingVerification, false);
  auto& store = trial.updates;
  FirmwareUpdater<DeviceTransport, OpenSslFirmwareSha256, am1::FirmwareUpdateStore, Device>
      updater(store, run.device, running, {&run.fixture.key, 1});
  updater.begin(0);
  if (reply == ManifestReply::NoOffer) run.manifestResponse = "HTTP/1.1 204 No Content\r\n\r\n";
  if (reply == ManifestReply::Unauthorized) run.manifestResponse = "HTTP/1.1 401 Unauthorized\r\n\r\n";
  if (reply == ManifestReply::BadSignature) run.manifestResponse[run.manifestResponse.find(fixture.signature)] ^= 1;

  am1app::AppCredentials credentials;
  am1app::PickupRecord pending{};
  bool erase = false;
  const char* chip = "000000000001";
  assert(credentials.begin(chip, pending, erase) == am1app::Credential::Missing);
  assert(credentials.savePickup(secret.c_str()));
  static std::function<void(am1::TrialSyncObservation)> observe;
  observe = [&](am1::TrialSyncObservation observation) {
    trial.service(run.now, true, observation, false, false);
  };
  auto report = [](am1::TrialSyncObservation observation) { observe(observation); };
  LinkScheduler links;
  am1app::AppLink app(links, store.record(), report);
  app.begin(chip, box, false);
  const string missing = "HTTP/1.1 " + std::to_string(checkInStatus) + " Missing\r\nContent-Length: 0\r\n\r\n";
  const bool shouldConfirm = reply == ManifestReply::NoOffer || reply == ManifestReply::SignedOffer;
  for (run.now = 0; run.now < am1::trialWindowMilliseconds; run.now += 10) {
    observe({am1::TrialSyncEvidence::ReadyForRequest});
    if (!updater.ownsConnection()) {
      scripted::stall = !checkInStatus;
      scripted::response = missing;
      app.service(run.now, am1app::kValidClock + run.now/1000, true, false, false);
    }
    scripted::stall = reply == ManifestReply::Timeout;
    run.activity.updateAlreadyInProgress = trial.pendingVerification();
    updater.service(run.now, run.activity, true, !app.busy(), box, app.messageCredential(), report);
    assert(scripted::open <= 1 && !run.device.starts && !run.device.switches && !rollbacks);
    if (run.now < 120000) assert(!run.device.requests && !confirmations);
    if (trial.pendingVerification()) assert(store.record().trialSequence == running.sequence);
  }
  scripted::stall = false;
  assert(confirmations == unsigned(shouldConfirm));
  observe({});
  observe = {};
  assert(rollbacks == unsigned(!shouldConfirm));
  // Interrupted requests retry after 1, 2 and 4 minutes. Other replies end the check.
  assert(run.device.requests == (reply == ManifestReply::Timeout ? 4u : 1u));
  if (shouldConfirm) assert(store.record().updateState == am1::UpdateState::Idle);
  else assert(string(store.record().lastUpdateError) == (checkInStatus ? "self_test_timeout" : am1::offlineSelfTestError));
  unsigned checkIns = 0, manifests = 0;
  for (const auto& request : scripted::requests) {
    if (request.find("POST /api/device/box/checkin ") == 0) { ++checkIns; continue; }
    assert(request.find("GET /api/device/box/firmware/manifest?") == 0);
    assert(request.find("\r\nAuthorization: Bearer " + secret + "\r\n") != string::npos);
    ++manifests;
  }
  assert(checkIns >= 2 && manifests >= 1);
}

void sharingBetweenRanges(const Fixture& fixture) {
  Run run(fixture);
  run.until(State::Downloading);
  while (run.device.flash.size() < firmwareChunkBytes) run.tick();
  assert(run.device.flash.size() == firmwareChunkBytes && !run.updater.ownsConnection());
  DeviceTransport checkIn;
  assert(checkIn.begin(am1app::host, am1app::port));
  run.connectionAvailable = false;
  const unsigned before = run.device.requests;
  for (unsigned i = 0; i < 20; ++i) run.tick();
  assert(scripted::open == 1 && run.device.requests == before && run.device.flash.size() == firmwareChunkBytes);
  checkIn.close();
  run.connectionAvailable = true;
  run.installed();
}

void replacedOffer(const Fixture& fixture) {
  Run run(fixture);
  run.changeImageResponse = [](string& response, unsigned chunk) {
    if (chunk == 1) response = "HTTP/1.1 404 No longer offered\r\n\r\n";
  };
  run.failed("release_not_offered");
  assert(run.device.flash.size() == firmwareChunkBytes && run.device.aborts == 1);
  const string replacement = "dddddddd-dddd-4ddd-8ddd-dddddddddddd";
  run.manifestResponse.replace(run.manifestResponse.find(releaseId), 36, replacement);
  run.changeImageResponse = {};
  run.now += 6 * 60 * 60000;
  run.until(State::ReadyToReboot);
  assert(run.device.starts == 2 && run.device.switches == 1 && run.device.flash == fixture.image);
  const auto& firstReplacement = scripted::requests.at(4);
  assert(firstReplacement.find("releases/" + replacement + "/image") != string::npos);
  assert(firstReplacement.find("Range: bytes=0-262143\r\n") != string::npos);
}

int main(int argc, char** argv) {
  assert(argc == 2);
  Fixture original(fixtureFile(argv[1], "manifest.txt"), fixtureFile(argv[1], "signature.hex"),
                   fixtureFile(argv[1], "public-key.hex"), "test-only");
  for (unsigned status : {404, 405, 410, 501, 0}) // Zero stalls the check-in until timeout.
    trialDuringCheckInFailure(original, status, ManifestReply::NoOffer);
  trialDuringCheckInFailure(original, 404, ManifestReply::SignedOffer);
  trialDuringCheckInFailure(original, 404, ManifestReply::BadSignature);
  trialDuringCheckInFailure(original, 404, ManifestReply::Unauthorized);
  trialDuringCheckInFailure(original, 404, ManifestReply::Timeout);
  trialDuringCheckInFailure(original, 0, ManifestReply::Timeout);
  bootInstalledImage(original, true);
  bootInstalledImage(original, false);
  scheduleAndHappyPath(original);
  protocolBounds(original);
  rejectedOffers(original);
  networkAndReset(original);
  rejectedImages(original);
  trialRecord(original);
  // Fixed TEST ONLY P-256 base point and public test scalars d=k=1. The image
  // is i % 251, crossing two full production-sized Range boundaries.
  Fixture large("am1-firmware-manifest-v1\ntarget=adafruit_feather_esp32s3_4mb_psram\nsequence=18\n"
                "version=range-TEST_ONLY\nlength=524305\nsha256=ef0be44b34790245e8531fcac682bd90c1e9f5e055f04a4127343e31735470e9\nkey_id=test-only-range\n",
                "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                "fa1d29f18d57900660ab06f514e8cafd574205a3d06d4100d610709f17fc86a6",
                "046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5", "test-only-range");
  for (bool record : {false,true}) {
    Run run(large);
    run.until(State::Downloading);
    assert(run.device.open);
    run.updater.suspend();
    run.network=false;
    if(record)run.updater.releaseForRecording(run.now);
    else {run.now+=5*60000;run.tick();}
    assert(!run.device.open && run.device.aborts==1 && !run.device.switches);
    run.failed(record?"recording_requested":"writer_timeout");
    run.tick();
    assert(run.device.aborts==1);
  }
  // A failed first sector, Range transition or final byte must never arm a trial.
  for (size_t offset : {size_t(0), size_t(firmwareChunkBytes), large.image.size()-1}) {
    Run run(large);
    run.device.failWriteAt = offset;
    run.failed("flash_write_failed");
    assert(run.device.aborts == 1 && !run.store.record().trialSequence);
  }
  for (unsigned damaged : {0u, 1u, 2u}) {
    Run run(large);
    run.changeImageResponse = [damaged](string& response, unsigned chunk) {
      if (chunk == damaged) response.back() ^= 1;
    };
    run.failed("image_digest_mismatch");
    assert(run.device.aborts == 1 && !run.store.record().trialSequence);
  }
  interruptedRanges(large);
  changedEtag(large);
  replacedOffer(large);
  sharingBetweenRanges(large);
  for (bool timeout : {false, true}) updateDuringCheckInFailures(large, timeout);
  puts("Firmware installer: signed offers, status and integrity failures, F5 gates, idle schedule and 256 KiB Range replay passed");
}

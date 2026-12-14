#include <CapturedSerial.h>
#include "../../FirmwareTrialRuntime.h"
#include "../../FirmwareUpdateDecision.h"
#include "../../Storage.h"

using namespace am1;

namespace {
constexpr auto pending = RunningImageState::PendingVerification;
constexpr auto valid = RunningImageState::Valid;
constexpr uint32_t sequence = firmwareReleaseSequence;
constexpr char requestId[] = "11111111-1111-4111-8111-111111111111";
int confirmations = 0, rollbacks = 0;
bool canConfirm = true;
struct SimulatedReboot {};
bool rebootOnRollback = false;
FirmwareUpdateRecord beforeReboot;

void reset() {
  Preferences::namespaces.clear();
  Preferences::readBackOK = Preferences::writeOK = Preferences::beginOK = true;
  Preferences::corruptBlobReadBack = false;
  Serial.lines.clear();
  confirmations = rollbacks = 0;
  canConfirm = true;
  rebootOnRollback = false;
}

size_t events(const char* event) {
  const std::string field = std::string("\"event\":\"") + event + "\"";
  size_t count = 0;
  for (size_t p = 0; (p = Serial.lines.find(field, p)) != std::string::npos; p += field.size()) ++count;
  return count;
}

FirmwareUpdateRecord persisted() {
  FirmwareUpdateStore reader;
  reader.load();
  return reader.record();
}

void stageTrial() {
  FirmwareUpdateStore updater;
  assert(updater.recordDownloading(sequence));
  assert(persisted().updateState == UpdateState::Downloading);
  assert(updater.recordVerifying(sequence));
  assert(persisted().updateState == UpdateState::Verifying);
  assert(updater.recordTrialAboutToStart(sequence));
  assert(persisted().trialSequence == sequence);
}
}

esp_err_t esp_ota_mark_app_valid_cancel_rollback() {
  ++confirmations;
  assert(persisted().trialSequence == sequence);
  return canConfirm ? ESP_OK : -1;
}

esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot() {
  ++rollbacks;
  beforeReboot = persisted(); // Capture what a reset at the call boundary would preserve.
  if (rebootOnRollback) throw SimulatedReboot{};
  return -1;                 // Exercise the IDF error path as well.
}

void installationAndFailedWrites() {
  reset();
  FirmwareUpdateStore updater;
  assert(!updater.recordTrialAboutToStart(0) && !updater.recordTrialAboutToStart(UINT32_MAX));
  assert(!updater.recordFailed(sequence, "bad code") && !updater.recordFailed(sequence, ""));
  assert(updater.recordFailed(sequence, "signature_mismatch"));
  assert(persisted().updateState == UpdateState::Failed);
  assert(!strcmp(persisted().lastUpdateError, "signature_mismatch"));
  for (auto* flag : {&Preferences::beginOK, &Preferences::writeOK, &Preferences::readBackOK}) {
    *flag = false;
    assert(!updater.recordTrialAboutToStart(sequence));
    assert(!updater.record().trialSequence && !strcmp(updater.record().lastUpdateError, "record_write_failed"));
    *flag = true;
  }
  Preferences::corruptBlobReadBack = true;
  assert(!updater.recordTrialAboutToStart(sequence));
  Preferences::corruptBlobReadBack = false;
  assert(updater.recordTrialAboutToStart(sequence));
  assert(updater.recordTrialAboutToStart(sequence));
  assert(events("trial_boot") == 1 && events("record_write_failed") == 4);
  assert(Preferences::namespaces.size() == 1 && Preferences::namespaces.at("am1-ota").size() == 1);
  assert(updater.recordFailed(sequence, "boot_partition_failed"));
  assert(!persisted().trialSequence && !strcmp(persisted().lastUpdateError, "boot_partition_failed"));
}

void confirmationAndReset() {
  reset();
  stageTrial();
  FirmwareTrialRuntime trial;
  trial.begin(pending);
  trial.service(15, true, nullptr, false, false);
  assert(confirmations == 0);
  canConfirm = false;
  trial.service(30, true, requestId, false, false);
  assert(confirmations == 1 && trial.pendingVerification() && persisted().trialSequence == sequence);
  canConfirm = true;
  Preferences::writeOK = false;
  trial.service(1031, true, nullptr, false, false);
  trial.service(700000, false, nullptr, false, false);
  assert(confirmations == 2 && rollbacks == 0 && !trial.pendingVerification());
  assert(trial.updates.record().updateState == UpdateState::Idle);
  assert(!strcmp(trial.updates.record().lastUpdateError, "record_write_failed"));
  assert(events("trial_started") == 1 && events("confirmed") == 1 && events("record_write_failed") == 1);
  assert(Serial.lines.find(requestId) != std::string::npos);
  Preferences::writeOK = true;
  FirmwareTrialRuntime reboot;
  reboot.begin(valid);
  assert(persisted().updateState == UpdateState::Idle && persisted().trialSequence == 0);
}

void timeoutWhileExporting() {
  reset();
  stageTrial();
  FirmwareTrialRuntime trial;
  trial.begin(pending);
  trial.service(600000, true, requestId, true, false);
  trial.service(659999, true, nullptr, true, false);
  trial.service(660000, true, nullptr, true, true);
  trial.service(UINT64_C(1) << 33, true, requestId, false, true);
  assert(trial.pendingVerification() && persisted().trialSequence == sequence);
  assert(!persisted().lastTrialBootFailedSequence && !confirmations && !rollbacks);
  assert(events("rollback_deferred") == 2); // Audio grace, then mount. No repeats.
  const uint64_t ejected = (UINT64_C(1) << 33) + 1;
  trial.service(ejected, true, nullptr, false, false);
  assert(rollbacks == 1 && confirmations == 0 && events("rollback_proceeding") == 1);
  assert(Serial.lines.find("usb_export_unmounted") != std::string::npos);
  assert(beforeReboot.lastTrialBootFailedSequence == sequence && !strcmp(beforeReboot.lastUpdateError, "self_test_timeout"));
  trial.service(ejected + 999, true, nullptr, false, false);
  assert(rollbacks == 1);
  trial.service(ejected + 1000, true, nullptr, false, true); // Mount still wins on an IDF retry.
  assert(rollbacks == 1);
  trial.service(ejected + 1001, true, nullptr, false, false);
  assert(rollbacks == 2 && events("rollback_failed") == 1);
}

void timeoutDuringLongHistoryDeletion() {
  reset();
  SD.files.clear();
  Storage storage;
  Experience box;
  assert(storage.begin(box));
  for (int id = 100; id < 104; ++id) {
    Message message{id, 0, 1000, false, true, 0, true};
    am1store::pathFor(id, message.path, sizeof(message.path));
    assert(box.append(message));
  }
  assert(storage.save(box));

  static FirmwareTrialRuntime trial;
  trial.begin(pending);
  rebootOnRollback = true;
  static unsigned boundaries = 0;
  storage.betweenCardRecords = [] {
    const uint64_t now = trialWindowMilliseconds + 30000 * boundaries++;
    trial.service(now, false, nullptr, true, false);
  };
  try {
    storage.eraseHistory(box, true, -1, 0);
    assert(false);
  } catch (const SimulatedReboot&) {
    assert(boundaries == 3 && rollbacks == 1 && events("rollback_deferred") == 1);
  }
  assert(!strcmp(beforeReboot.lastUpdateError, "self_test_timeout"));
  Storage reboot;
  Experience recovered;
  assert(reboot.begin(recovered) && recovered.count == 2);
  assert(reboot.byId(102) && reboot.byId(103));
}

void bootloaderRollbackAndUnreadableRecord() {
  reset();
  FirmwareUpdateStore updater;
  assert(updater.recordTrialAboutToStart(sequence + 1)); // Reset into the previous image.
  FirmwareTrialRuntime reverted;
  reverted.begin(valid);
  const auto history = persisted().lastTrialBootFailedSequence;
  assert(history == sequence + 1 && !persisted().trialSequence);
  assert(!strcmp(persisted().lastUpdateError, "trial_boot_failed") && events("rolled_back") == 1);
  RunningFirmwareRelease running{"test", sequence, 4096};
  OfferedFirmwareRelease offer{true, "test", sequence + 1, 4096};
  assert(decideFirmwareUpdate(offer, running, {}, {history}) == FirmwareUpdateDecision::WithheldAfterFailedTrialBoot);
  assert(!reverted.updates.recordTrialAboutToStart(offer.sequence));
  ++offer.sequence;
  assert(decideFirmwareUpdate(offer, running, {}, {history}) == FirmwareUpdateDecision::DownloadAndInstall);
  assert(reverted.updates.recordDownloading(offer.sequence));
  assert(persisted().lastTrialBootFailedSequence == history);

  Preferences::namespaces["am1-ota"]["record"] = "truncated";
  FirmwareTrialRuntime usb;
  usb.begin(RunningImageState::Undefined);
  usb.service(600001, true, requestId, false, false);
  assert(usb.updates.record().updateState == UpdateState::Idle && !confirmations && !rollbacks);
  FirmwareTrialRuntime orphan;
  orphan.begin(pending);
  assert(orphan.pendingVerification() && persisted().trialSequence == sequence);
  orphan.service(100, true, requestId, false, false);
  assert(confirmations == 1 && persisted().updateState == UpdateState::Idle);
}

int main() {
  installationAndFailedWrites();
  confirmationAndReset();
  timeoutWhileExporting();
  timeoutDuringLongHistoryDeletion();
  bootloaderRollbackAndUnreadableRecord();
  puts("Trial NVS read-back, IDF call ordering, USB defer/eject, recovery, and F2 handoff passed");
}

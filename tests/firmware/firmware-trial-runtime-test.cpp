#define AM1_FIRMWARE_RELEASE_SEQUENCE 2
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
  updater.load();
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
  trial.begin(pending, true);
  trial.service(15, true, {}, false, false);
  assert(confirmations == 0);
  canConfirm = false;
  trial.service(30, true, {TrialSyncEvidence::Succeeded, requestId}, false, false);
  assert(confirmations == 1 && trial.pendingVerification() && persisted().trialSequence == sequence);
  canConfirm = true;
  Preferences::writeOK = false;
  trial.service(1031, true, {}, false, false);
  trial.service(700000, false, {}, false, false);
  assert(confirmations == 2 && rollbacks == 0 && !trial.pendingVerification());
  assert(trial.updates.record().updateState == UpdateState::Idle);
  assert(!strcmp(trial.updates.record().lastUpdateError, "record_write_failed"));
  assert(events("trial_started") == 1 && events("confirmed") == 1 && events("record_write_failed") == 1);
  assert(Serial.lines.find(requestId) != std::string::npos);
  Preferences::writeOK = true;
  FirmwareTrialRuntime reboot;
  reboot.begin(valid, true);
  assert(persisted().updateState == UpdateState::Idle && persisted().trialSequence == 0);
}

void timeoutWhileExporting() {
  reset();
  stageTrial();
  FirmwareTrialRuntime trial;
  trial.begin(pending, true);
  trial.service(599999, true, {TrialSyncEvidence::Inconclusive, requestId}, true, false);
  trial.service(600000, true, {TrialSyncEvidence::Succeeded, requestId}, true, false);
  trial.service(659999, true, {}, true, false);
  trial.service(660000, true, {}, true, true);
  trial.service(UINT64_C(1) << 33, true, {TrialSyncEvidence::Succeeded, requestId}, false, true);
  assert(trial.pendingVerification() && persisted().trialSequence == sequence);
  assert(!persisted().lastTrialBootFailedSequence && !confirmations && !rollbacks);
  assert(events("rollback_deferred") == 2); // Audio grace, then mount. No repeats.
  const uint64_t ejected = (UINT64_C(1) << 33) + 1;
  trial.service(ejected, true, {}, false, false);
  assert(rollbacks == 1 && confirmations == 0 && events("rollback_proceeding") == 1);
  assert(Serial.lines.find("usb_export_unmounted") != std::string::npos);
  assert(beforeReboot.lastTrialBootFailedSequence == sequence && !strcmp(beforeReboot.lastUpdateError, "self_test_timeout"));
  trial.service(ejected + 999, true, {}, false, false);
  assert(rollbacks == 1);
  trial.service(ejected + 1000, true, {}, false, true); // Mount still wins on an IDF retry.
  assert(rollbacks == 1);
  trial.service(ejected + 1001, true, {}, false, false);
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
  trial.begin(pending, true);
  rebootOnRollback = true;
  static unsigned boundaries = 0;
  storage.betweenCardRecords = [] {
    const uint64_t now = trialWindowMilliseconds + 30000 * boundaries++;
    trial.service(now, false, {}, true, false);
  };
  try {
    storage.eraseHistory(box, true, -1, 0);
    assert(false);
  } catch (const SimulatedReboot&) {
    assert(boundaries == 3 && rollbacks == 1 && events("rollback_deferred") == 1);
  }
  assert(!strcmp(beforeReboot.lastUpdateError, offlineSelfTestError));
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
  reverted.begin(valid, false); // Panic/watchdog reset with no explicit rollback marker.
  const auto history = persisted();
  assert(history.lastTrialBootFailedSequence == sequence + 1 && !persisted().trialSequence);
  assert(!strcmp(persisted().lastUpdateError, "trial_boot_failed") && events("rolled_back") == 1);
  RunningFirmwareRelease running{"test", sequence, 4096};
  OfferedFirmwareRelease offer{true, "test", sequence + 1, 4096};
  assert(decideFirmwareUpdate(offer, running, {}, history) == FirmwareUpdateDecision::WithheldAfterFailedTrialBoot);
  assert(!reverted.updates.recordTrialAboutToStart(offer.sequence));
  ++offer.sequence;
  assert(decideFirmwareUpdate(offer, running, {}, history) == FirmwareUpdateDecision::DownloadAndInstall);
  assert(reverted.updates.recordDownloading(offer.sequence));
  assert(persisted().lastTrialBootFailedSequence == history.lastTrialBootFailedSequence);

  Preferences::namespaces["am1-ota"]["record"] = "truncated";
  FirmwareTrialRuntime usb;
  usb.begin(RunningImageState::Undefined, true);
  usb.service(600001, true, {TrialSyncEvidence::Succeeded, requestId}, false, false);
  assert(!usb.updates.readable() && !confirmations && !rollbacks);
  assert(!usb.updates.recordDownloading(sequence+2));
  FirmwareTrialRuntime orphan;
  orphan.begin(pending, true);
  assert(orphan.pendingVerification() && !orphan.updates.readable());
  orphan.service(100, true, {TrialSyncEvidence::Succeeded, requestId}, false, false);
  assert(!confirmations && !orphan.updates.readable());
  orphan.service(trialWindowMilliseconds,true,{},false,false);
  assert(rollbacks==1 && !confirmations);
  assert(Preferences::namespaces["am1-ota"]["record"]=="truncated");
}

void offlineRetryBudget() {
  reset();
  const RunningFirmwareRelease previousRelease{"test", sequence - 1, 4096};
  const OfferedFirmwareRelease offer{true, "test", sequence, 4096};
  for (unsigned attempt = 1; attempt <= 3; ++attempt) {
    stageTrial();
    assert(offlineFailuresFor(persisted(), sequence) == attempt - 1);
    FirmwareTrialRuntime trial;
    trial.begin(pending, true);
    if (attempt > 1) trial.service(100, true, {TrialSyncEvidence::NoResponse, requestId}, false, false);
    trial.service(trialWindowMilliseconds, false, {}, false, false);
    trial.service(trialWindowMilliseconds + 1000, false, {}, false, false); // IDF retries the same rollback.
    assert(rollbacks == int(attempt * 2) && events("rollback_proceeding") == attempt);
    assert(beforeReboot.trialSequence == sequence && beforeReboot.offlineFailureCount == attempt);
    assert(!strcmp(beforeReboot.lastUpdateError, offlineSelfTestError));
    const auto logFields = std::string("\"failure_class\":\"offline_during_self_test\",\"attempt\":")
                         + std::to_string(attempt) + ",\"max_attempts\":3";
    assert(Serial.lines.find(logFields) != std::string::npos);

    FirmwareTrialRuntime reverted(previousRelease.sequence);
    reverted.begin(valid, true);
    FirmwareTrialRuntime reboot(previousRelease.sequence);
    reboot.begin(valid, false); // A later reset must not count the same rollback again.
    const auto saved = persisted();
    assert(saved.updateState == UpdateState::RolledBack && !saved.trialSequence);
    assert(!strcmp(saved.lastUpdateError, offlineSelfTestError));
    assert(saved.offlineFailureSequence == sequence && saved.offlineFailureCount == attempt);
    assert(isReleaseSequenceBlocked(saved, sequence) == (attempt == 3));
    assert(decideFirmwareUpdate(offer, previousRelease, {}, saved) == (attempt == 3
           ? FirmwareUpdateDecision::WithheldAfterFailedTrialBoot : FirmwareUpdateDecision::DownloadAndInstall));
  }
  FirmwareUpdateStore installer;
  installer.load();
  assert(!installer.recordDownloading(sequence) && !installer.recordTrialAboutToStart(sequence));
  auto& blob = Preferences::namespaces.at("am1-ota").at("record");
  blob[14] ^= 1;
  const auto corrupt = persisted();
  assert(corrupt.updateState == UpdateState::Failed && isReleaseSequenceBlocked(corrupt,sequence));
  assert(!strcmp(corrupt.lastUpdateError,"update_record_unreadable"));
  blob[14] ^= 1;
  assert(offlineFailuresFor(installer.record(), sequence + 1) == 0);
  assert(installer.recordTrialAboutToStart(sequence + 1));
  assert(!persisted().offlineFailureCount && isReleaseSequenceBlocked(persisted(), sequence));
}

void confirmationClearsOfflineCount() {
  reset();
  stageTrial();
  FirmwareTrialRuntime trial;
  trial.begin(pending, true);
  trial.service(trialWindowMilliseconds, false, {}, false, false);
  FirmwareTrialRuntime reverted(sequence - 1);
  reverted.begin(valid, true);
  stageTrial();
  assert(persisted().offlineFailureCount == 1);
  FirmwareTrialRuntime retry;
  retry.begin(pending, true);
  retry.service(25, true, {TrialSyncEvidence::Succeeded, requestId}, false, false);
  const auto saved = persisted();
  assert(confirmations == 1 && saved.updateState == UpdateState::Idle);
  assert(!saved.offlineFailureCount && !saved.offlineFailureSequence && !saved.lastUpdateError[0]);
}

void permanentFailures() {
  reset();
  stageTrial();
  FirmwareTrialRuntime trial;
  trial.begin(pending, true);
  trial.service(20, true, {TrialSyncEvidence::ServerRejected, requestId}, false, false);
  trial.service(30, false, {TrialSyncEvidence::NoResponse, ""}, false, false);
  trial.service(trialWindowMilliseconds, false, {}, false, false);
  assert(rollbacks == 1 && Serial.lines.find("\"failure_class\":\"server_rejected\",\"attempt\":1") != std::string::npos);
  assert(Serial.lines.find(requestId) != std::string::npos);
  FirmwareTrialRuntime reverted(sequence - 1);
  reverted.begin(valid, true);
  assert(isReleaseSequenceBlocked(persisted(), sequence) && !persisted().offlineFailureCount);
  assert(!strcmp(persisted().lastUpdateError, "self_test_timeout"));

  reset();
  stageTrial();
  FirmwareTrialRuntime offline;
  offline.begin(pending, true);
  offline.service(trialWindowMilliseconds, false, {}, false, false);
  assert(persisted().offlineFailureCount == 1);
  reverted.begin(valid, false); // Watchdog after the offline marker, before IDF could reboot.
  assert(isReleaseSequenceBlocked(persisted(), sequence) && !persisted().offlineFailureCount);
  assert(!strcmp(persisted().lastUpdateError, "trial_boot_failed"));
}

int main() {
  {
    reset();
    FirmwareTrialRuntime trial;
    trial.begin(pending, false);
    assert(!trial.blocksNewCapture(599999) && trial.blocksNewCapture(600000));
    assert(!trial.mustFinishCapture(659999) && trial.mustFinishCapture(660000));
    FirmwareTrialRuntime normal;
    normal.begin(valid, false);
    assert(!normal.blocksNewCapture(UINT64_MAX) && !normal.mustFinishCapture(UINT64_MAX));
  }
  reset();
  stageTrial();
  FirmwareTrialRuntime oldImage(sequence-1);
  oldImage.begin(valid,false,true);
  assert(!strcmp(persisted().lastUpdateError,"selection_interrupted"));
  assert(!isReleaseSequenceBlocked(persisted(),sequence) && oldImage.updates.recordDownloading(sequence));
  installationAndFailedWrites();
  confirmationAndReset();
  timeoutWhileExporting();
  timeoutDuringLongHistoryDeletion();
  bootloaderRollbackAndUnreadableRecord();
  offlineRetryBudget();
  confirmationClearsOfflineCount();
  permanentFailures();
  puts("Trial NVS, three offline attempts, permanent failures, confirmation, USB deferral and F2 handoff passed");
}

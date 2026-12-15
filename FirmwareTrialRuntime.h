#pragma once
#include <esp_ota_ops.h>
#include "FirmwareRelease.h"
#include "FirmwareUpdateStore.h"

namespace am1 {
class FirmwareTrialRuntime {
  const uint32_t runningSequence;
  RunningImageState image = RunningImageState::Other;
  enum class Deferral { None, AudioOrCard, UsbExport } deferral = Deferral::None;
  TrialSyncEvidence syncEvidence = TrialSyncEvidence::NoNetwork;
  char syncRequestId[37]{};
  uint64_t retryAfter = 0;
  bool rollbackStarted = false;
  bool otaCallFailed = false;

  void confirm(uint64_t now) {
    const auto result = esp_ota_mark_app_valid_cancel_rollback();
    if (result != ESP_OK) {
      retryAfterError(now, "confirm_failed", result, syncRequestId);
      return;
    }
    image = RunningImageState::Valid;
    updates.applyBootRecord(confirmedTrial(updates.record()), runningSequence, "confirmed", syncRequestId);
    logUpdate("confirmed", runningSequence, "operational_sync", syncRequestId);
  }

  void rollBack(uint64_t now, bool offline) {
    if (!rollbackStarted) {
      rollbackStarted = true;
      const auto next = timedOutTrial(updates.record(), runningSequence, offline);
      updates.applyBootRecord(next, runningSequence, next.lastUpdateError, syncRequestId);
      const char* failure = syncEvidence == TrialSyncEvidence::ServerRejected ? "server_rejected" : next.lastUpdateError;
      logRollback("rollback_proceeding", next, runningSequence,
                  deferral == Deferral::UsbExport ? "usb_export_unmounted" : next.lastUpdateError, failure, syncRequestId);
      otaCallFailed = false;
    }
    const auto result = esp_ota_mark_app_invalid_rollback_and_reboot();
    // Success reboots inside IDF. A returned failure leaves the trial unconfirmed.
    retryAfterError(now, "rollback_failed", result, syncRequestId);
  }

  void retryAfterError(uint64_t now, const char* event, esp_err_t error, const char* requestId) {
    if (!otaCallFailed) logUpdate(event, runningSequence, esp_err_to_name(error), requestId);
    otaCallFailed = true;
    retryAfter = now + 1000;
  }

public:
  explicit FirmwareTrialRuntime(uint32_t sequence = firmwareReleaseSequence) : runningSequence(sequence) {}
  FirmwareUpdateStore updates{false}; // F4 logs each staging transition with request and release IDs.

  void begin(RunningImageState state, bool previousTrialInvalidated, bool preparedOnly=false) {
    image = state;
    updates.load();
    const auto& saved = updates.record();
    const auto next = reconcileTrialBoot(saved, runningSequence, state, previousTrialInvalidated, preparedOnly);
    const uint32_t previousTrial = saved.trialSequence;
    if (previousTrial != next.trialSequence) {
      const char* reason = next.updateState == UpdateState::RolledBack ? next.lastUpdateError : "boot_reconciliation";
      updates.applyBootRecord(next, previousTrial ? previousTrial : runningSequence, reason);
      if (next.updateState == UpdateState::RolledBack) logRollback("rolled_back", next, previousTrial, reason, next.lastUpdateError);
      else if (state == RunningImageState::Valid) logUpdate("confirmed", runningSequence, "already_valid");
    }
    if (pendingVerification()) logUpdate("trial_started", runningSequence, "pending_verify");
  }

  bool pendingVerification() const { return image == RunningImageState::PendingVerification; }

  bool blocksNewCapture(uint64_t now) const {
    return pendingVerification() && now >= trialWindowMilliseconds;
  }
  bool mustFinishCapture(uint64_t now) const {
    return pendingVerification() && now >= trialWindowMilliseconds + trialBusyGraceMilliseconds;
  }

  void service(uint64_t now, bool wifiConnected, TrialSyncObservation observation,
               bool audioOrCardBusy, bool usbExportMounted) {
    if (!pendingVerification()) return;
    // A broken retry record cannot establish which trial was staged. Preserve
    // the original bytes and use the usual bounded rollback and USB rules.
    if (!updates.readable()) observation.evidence=TrialSyncEvidence::Inconclusive;
    if (now < trialWindowMilliseconds && (observation.evidence > syncEvidence ||
        (observation.evidence == syncEvidence && observation.requestId[0]))) {
      syncEvidence = observation.evidence;
      snprintf(syncRequestId, sizeof(syncRequestId), "%s", observation.requestId);
    }
    const auto decision = decideTrialBoot(image, now, wifiConnected, syncEvidence,
                                          audioOrCardBusy, usbExportMounted);
    if (decision == TrialDecision::DeferRollBack) {
      const auto reason = usbExportMounted ? Deferral::UsbExport : Deferral::AudioOrCard;
      if (deferral != reason) logUpdate("rollback_deferred", runningSequence,
                                        usbExportMounted ? "usb_export_mounted" : "audio_or_card_busy");
      deferral = reason;
    } else if ((decision == TrialDecision::RollBackNow || decision == TrialDecision::RollBackOffline)
               && (!rollbackStarted || now >= retryAfter)) {
      rollBack(now, decision == TrialDecision::RollBackOffline);
    } else if (decision == TrialDecision::ConfirmImage && now >= retryAfter) {
      confirm(now);
    }
  }
};
}

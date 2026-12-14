#pragma once
#include <esp_ota_ops.h>
#include "FirmwareRelease.h"
#include "FirmwareUpdateStore.h"

namespace am1 {
class FirmwareTrialRuntime {
  RunningImageState image = RunningImageState::Other;
  enum class Deferral { None, AudioOrCard, UsbExport } deferral = Deferral::None;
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
    updates.applyBootRecord(updateInState(updates.record(), UpdateState::Idle), firmwareReleaseSequence, "confirmed", syncRequestId);
    logUpdate("confirmed", firmwareReleaseSequence, "operational_sync", syncRequestId);
  }

  void rollBack(uint64_t now) {
    if (!rollbackStarted) {
      rollbackStarted = true;
      updates.applyBootRecord(timedOutTrial(updates.record(), firmwareReleaseSequence),
                              firmwareReleaseSequence, "self_test_timeout");
      logUpdate("rollback_proceeding", firmwareReleaseSequence,
                deferral == Deferral::UsbExport ? "usb_export_unmounted" : "self_test_timeout");
      otaCallFailed = false;
    }
    const auto result = esp_ota_mark_app_invalid_rollback_and_reboot();
    // Success reboots inside IDF. A returned failure leaves the trial unconfirmed.
    retryAfterError(now, "rollback_failed", result, "");
  }

  void retryAfterError(uint64_t now, const char* event, esp_err_t error, const char* requestId) {
    if (!otaCallFailed) logUpdate(event, firmwareReleaseSequence, esp_err_to_name(error), requestId);
    otaCallFailed = true;
    retryAfter = now + 1000;
  }

public:
  FirmwareUpdateStore updates;

  void begin(RunningImageState state) {
    image = state;
    updates.load();
    const auto& saved = updates.record();
    const auto next = reconcileTrialBoot(saved, firmwareReleaseSequence, state);
    const uint32_t previousTrial = saved.trialSequence;
    if (previousTrial != next.trialSequence) {
      const char* reason = next.updateState == UpdateState::RolledBack ? next.lastUpdateError : "boot_reconciliation";
      updates.applyBootRecord(next, previousTrial ? previousTrial : firmwareReleaseSequence, reason);
      if (next.updateState == UpdateState::RolledBack) logUpdate("rolled_back", previousTrial, reason);
      else if (state == RunningImageState::Valid) logUpdate("confirmed", firmwareReleaseSequence, "already_valid");
    }
    if (pendingVerification()) logUpdate("trial_started", firmwareReleaseSequence, "pending_verify");
  }

  bool pendingVerification() const { return image == RunningImageState::PendingVerification; }

  void service(uint64_t now, bool wifiConnected, const char* successfulSyncRequestId,
               bool audioOrCardBusy, bool usbExportMounted) {
    if (!pendingVerification()) return;
    if (successfulSyncRequestId && now < trialWindowMilliseconds)
      snprintf(syncRequestId, sizeof(syncRequestId), "%s", successfulSyncRequestId);
    const auto decision = decideTrialBoot(image, now, wifiConnected, syncRequestId[0],
                                          audioOrCardBusy, usbExportMounted);
    if (decision == TrialDecision::DeferRollBack) {
      const auto reason = usbExportMounted ? Deferral::UsbExport : Deferral::AudioOrCard;
      if (deferral != reason) logUpdate("rollback_deferred", firmwareReleaseSequence,
                                        usbExportMounted ? "usb_export_mounted" : "audio_or_card_busy");
      deferral = reason;
    } else if (decision == TrialDecision::RollBackNow && (!rollbackStarted || now >= retryAfter)) {
      rollBack(now);
    } else if (decision == TrialDecision::ConfirmImage && now >= retryAfter) {
      confirm(now);
    }
  }
};
}

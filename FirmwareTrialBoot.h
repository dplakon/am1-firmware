#pragma once
#include "FirmwareUpdateRecord.h"

namespace am1 {
constexpr uint64_t trialWindowMilliseconds = 10 * 60 * 1000;
constexpr uint64_t trialBusyGraceMilliseconds = 60 * 1000;

enum class RunningImageState { PendingVerification, Valid, Undefined, Other };
enum class TrialDecision { KeepWaiting, ConfirmImage, RollBackNow, DeferRollBack, NothingToConfirm };

inline TrialDecision decideTrialBoot(RunningImageState state, uint64_t millisecondsSinceBoot,
                                     bool wifiConnected, bool serverSyncSucceeded,
                                     bool audioOrCardBusy, bool usbExportMounted) {
  if (state != RunningImageState::PendingVerification) return TrialDecision::NothingToConfirm;
  if (millisecondsSinceBoot < trialWindowMilliseconds)
    return wifiConnected && serverSyncSucceeded ? TrialDecision::ConfirmImage : TrialDecision::KeepWaiting;
  const uint64_t sinceExpiry = millisecondsSinceBoot - trialWindowMilliseconds;
  if (usbExportMounted || (audioOrCardBusy && sinceExpiry < trialBusyGraceMilliseconds))
    return TrialDecision::DeferRollBack;
  return TrialDecision::RollBackNow;
}

inline FirmwareUpdateRecord updateInState(const FirmwareUpdateRecord& previous, UpdateState state) {
  FirmwareUpdateRecord next;
  next.lastTrialBootFailedSequence = previous.lastTrialBootFailedSequence;
  next.updateState = state;
  return next;
}

inline FirmwareUpdateRecord startedTrial(const FirmwareUpdateRecord& previous, uint32_t sequence) {
  auto next = updateInState(previous, UpdateState::TrialBoot);
  next.trialSequence = sequence;
  return next;
}

inline FirmwareUpdateRecord timedOutTrial(const FirmwareUpdateRecord& previous, uint32_t sequence) {
  auto next = startedTrial(previous, sequence);
  next.lastTrialBootFailedSequence = sequence;
  strcpy(next.lastUpdateError, "self_test_timeout");
  return next;
}

inline FirmwareUpdateRecord reconcileTrialBoot(const FirmwareUpdateRecord& saved, uint32_t runningSequence,
                                              RunningImageState state) {
  if (saved.trialSequence && saved.trialSequence != runningSequence) {
    FirmwareUpdateRecord next;
    next.lastTrialBootFailedSequence = saved.trialSequence;
    next.updateState = UpdateState::RolledBack;
    const bool timedOut = saved.lastTrialBootFailedSequence == saved.trialSequence
                       && strcmp(saved.lastUpdateError, "self_test_timeout") == 0;
    strcpy(next.lastUpdateError, timedOut ? "self_test_timeout" : "trial_boot_failed");
    return next;
  }
  if (state == RunningImageState::PendingVerification && !saved.trialSequence)
    return startedTrial(saved, runningSequence); // Even a missing record cannot bypass the self-test.
  if (saved.trialSequence && (state == RunningImageState::Valid || state == RunningImageState::Undefined))
    return updateInState(saved, UpdateState::Idle); // Reset after IDF confirmed, or a USB reflash.
  return saved;
}
}

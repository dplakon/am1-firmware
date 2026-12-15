#pragma once
#include "FirmwareUpdateRecord.h"
#include <algorithm>

namespace am1 {
constexpr uint64_t trialWindowMilliseconds = 10 * 60 * 1000;
constexpr uint64_t trialBusyGraceMilliseconds = 60 * 1000;

enum class RunningImageState { PendingVerification, Valid, Undefined, Other };
// Strongest evidence seen within the window wins. A lost connection cannot erase a rejection.
enum class TrialSyncEvidence { NoNetwork, ReadyForRequest, NoResponse, Inconclusive, ServerRejected, Succeeded };
struct TrialSyncObservation {
  TrialSyncEvidence evidence = TrialSyncEvidence::NoNetwork;
  const char* requestId = "";
};

// Until network time is available the Box cannot open its authenticated HTTPS connection.
constexpr TrialSyncEvidence trialNetworkEvidence(bool wifiConnected, bool hasNetworkTime) {
  return wifiConnected && hasNetworkTime ? TrialSyncEvidence::ReadyForRequest : TrialSyncEvidence::NoNetwork;
}
enum class TrialDecision { KeepWaiting, ConfirmImage, RollBackOffline, RollBackNow, DeferRollBack, NothingToConfirm };

inline TrialDecision decideTrialBoot(RunningImageState state, uint64_t millisecondsSinceBoot,
                                     bool wifiConnected, TrialSyncEvidence evidence,
                                     bool audioOrCardBusy, bool usbExportMounted) {
  if (state != RunningImageState::PendingVerification) return TrialDecision::NothingToConfirm;
  if (millisecondsSinceBoot < trialWindowMilliseconds)
    return wifiConnected && evidence == TrialSyncEvidence::Succeeded ? TrialDecision::ConfirmImage : TrialDecision::KeepWaiting;
  const uint64_t sinceExpiry = millisecondsSinceBoot - trialWindowMilliseconds;
  if (usbExportMounted || (audioOrCardBusy && sinceExpiry < trialBusyGraceMilliseconds))
    return TrialDecision::DeferRollBack;
  if (evidence == TrialSyncEvidence::NoNetwork || evidence == TrialSyncEvidence::NoResponse)
    return TrialDecision::RollBackOffline;
  return TrialDecision::RollBackNow;
}

inline FirmwareUpdateRecord updateInState(const FirmwareUpdateRecord& previous, UpdateState state) {
  FirmwareUpdateRecord next;
  next.lastTrialBootFailedSequence = previous.lastTrialBootFailedSequence;
  next.offlineFailureSequence = previous.offlineFailureSequence;
  next.offlineFailureCount = previous.offlineFailureCount;
  next.updateState = state;
  return next;
}

inline FirmwareUpdateRecord startedTrial(const FirmwareUpdateRecord& previous, uint32_t sequence) {
  auto next = updateInState(previous, UpdateState::TrialBoot);
  if (previous.offlineFailureSequence != sequence) {
    next.offlineFailureSequence = 0;
    next.offlineFailureCount = 0;
  }
  next.trialSequence = sequence;
  return next;
}

inline FirmwareUpdateRecord confirmedTrial(const FirmwareUpdateRecord& previous) {
  FirmwareUpdateRecord next;
  next.lastTrialBootFailedSequence = previous.lastTrialBootFailedSequence;
  return next;
}

inline FirmwareUpdateRecord timedOutTrial(const FirmwareUpdateRecord& previous, uint32_t sequence, bool offline) {
  auto next = startedTrial(previous, sequence);
  if (offline) {
    next.offlineFailureSequence = sequence;
    if (next.offlineFailureCount < maximumOfflineAttempts) ++next.offlineFailureCount;
  }
  if (!offline || next.offlineFailureCount == maximumOfflineAttempts) next.lastTrialBootFailedSequence = std::max(previous.lastTrialBootFailedSequence,sequence);
  strcpy(next.lastUpdateError, offline ? offlineSelfTestError : "self_test_timeout");
  return next;
}

inline FirmwareUpdateRecord reconcileTrialBoot(const FirmwareUpdateRecord& saved, uint32_t runningSequence,
                                              RunningImageState state, bool previousTrialInvalidated, bool preparedOnly=false) {
  if (saved.trialSequence && saved.trialSequence != runningSequence) {
    if(preparedOnly && !saved.lastUpdateError[0]){
      auto interrupted=updateInState(saved,UpdateState::Failed);
      strcpy(interrupted.lastUpdateError,"selection_interrupted");
      return interrupted;
    }
    auto next = updateInState(saved, UpdateState::RolledBack);
    const bool markedOffline = offlineFailuresFor(saved, saved.trialSequence) && !strcmp(saved.lastUpdateError, offlineSelfTestError);
    if (markedOffline && previousTrialInvalidated) {
      strcpy(next.lastUpdateError, offlineSelfTestError); // Already counted before the rollback call.
    } else {
      // A watchdog can abort the trial after the marker was saved but before IDF invalidated the slot.
      if (markedOffline) {
        --next.offlineFailureCount;
        if (!next.offlineFailureCount) next.offlineFailureSequence = 0;
      }
      next.lastTrialBootFailedSequence = std::max(saved.lastTrialBootFailedSequence,saved.trialSequence);
      const bool timedOut = saved.lastTrialBootFailedSequence == saved.trialSequence
                         && strcmp(saved.lastUpdateError, "self_test_timeout") == 0;
      strcpy(next.lastUpdateError, timedOut ? "self_test_timeout" : "trial_boot_failed");
    }
    return next;
  }
  if (state == RunningImageState::PendingVerification && !saved.trialSequence)
    return startedTrial(saved, runningSequence); // Even a missing record cannot bypass the self-test.
  if (saved.trialSequence && (state == RunningImageState::Valid || state == RunningImageState::Undefined))
    return confirmedTrial(saved); // Reset after IDF confirmed, or a USB reflash.
  return saved;
}
}

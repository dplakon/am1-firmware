#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../../FirmwareTrialBoot.h"

using namespace am1;

void trialDecisions() {
  static_assert(trialWindowMilliseconds == 600000 && trialBusyGraceMilliseconds == 60000);
  constexpr auto pending = RunningImageState::PendingVerification;
  using Evidence = TrialSyncEvidence;
  for (auto network : {trialNetworkEvidence(false, true), trialNetworkEvidence(true, false), Evidence::NoResponse})
    assert(decideTrialBoot(pending, trialWindowMilliseconds, true, network, false, false) == TrialDecision::RollBackOffline);
  for (auto failure : {trialNetworkEvidence(true, true), Evidence::ServerRejected, Evidence::Inconclusive})
    assert(decideTrialBoot(pending, trialWindowMilliseconds, false, failure, false, false) == TrialDecision::RollBackNow);
  for (auto state : {RunningImageState::Undefined, RunningImageState::Valid, RunningImageState::Other}) {
    assert(decideTrialBoot(state, 1, true, TrialSyncEvidence::Succeeded, false, false) == TrialDecision::NothingToConfirm);
    assert(decideTrialBoot(state, 660000, false, TrialSyncEvidence::NoResponse, false, false) == TrialDecision::NothingToConfirm);
  }
  assert(decideTrialBoot(pending, 0, false, TrialSyncEvidence::Succeeded, false, false) == TrialDecision::KeepWaiting);
  assert(decideTrialBoot(pending, 599999, true, TrialSyncEvidence::NoResponse, false, false) == TrialDecision::KeepWaiting);
  assert(decideTrialBoot(pending, 599999, true, TrialSyncEvidence::Succeeded, true, true) == TrialDecision::ConfirmImage);
  assert(decideTrialBoot(pending, 600000, true, TrialSyncEvidence::Succeeded, false, false) == TrialDecision::RollBackNow);
  assert(decideTrialBoot(pending, 600000, false, TrialSyncEvidence::NoResponse, true, false) == TrialDecision::DeferRollBack);
  assert(decideTrialBoot(pending, 659999, true, TrialSyncEvidence::Succeeded, true, false) == TrialDecision::DeferRollBack);
  assert(decideTrialBoot(pending, 660000, true, TrialSyncEvidence::Succeeded, true, false) == TrialDecision::RollBackNow);
  assert(decideTrialBoot(pending, 600001, false, TrialSyncEvidence::NoResponse, false, false) == TrialDecision::RollBackOffline);
  for (bool busy : {false, true}) {
    assert(decideTrialBoot(pending, 660000, true, TrialSyncEvidence::Succeeded, busy, true) == TrialDecision::DeferRollBack);
    assert(decideTrialBoot(pending, UINT64_MAX, true, TrialSyncEvidence::Succeeded, busy, true) == TrialDecision::DeferRollBack);
    assert(decideTrialBoot(pending, UINT64_MAX, true, TrialSyncEvidence::Succeeded, busy, false) == TrialDecision::RollBackNow);
  }
}

void assertIdle(const FirmwareUpdateRecord& record, uint32_t previousFailure = 0) {
  assert(record.updateState == UpdateState::Idle && !record.trialSequence && !record.lastUpdateError[0]);
  assert(record.lastTrialBootFailedSequence == previousFailure);
  assert(!record.offlineFailureSequence && !record.offlineFailureCount);
}

void recordCodec() {
  UpdateRecordBlob bytes;
  auto record = startedTrial({}, INT32_MAX);
  record.lastTrialBootFailedSequence = 7;
  record.offlineFailureSequence = 8;
  record.offlineFailureCount = 2;
  memset(record.lastUpdateError, 'z', 64);
  assert(encodeUpdateRecord(record, bytes));
  auto decoded = decodeUpdateRecord(bytes, sizeof(bytes));
  assert(decoded.updateState == record.updateState && decoded.trialSequence == record.trialSequence);
  assert(decoded.lastTrialBootFailedSequence == 7 && !strcmp(decoded.lastUpdateError, record.lastUpdateError));
  assert(decoded.offlineFailureSequence == 8 && decoded.offlineFailureCount == 2);
  assertIdle(decodeUpdateRecord(nullptr, sizeof(bytes)));
  for (size_t n = 0; n < sizeof(bytes); ++n) assertIdle(decodeUpdateRecord(bytes, n));
  assertIdle(decodeUpdateRecord(bytes, sizeof(bytes) + 1));
  for (size_t i = 0; i < sizeof(bytes); ++i) {
    bytes[i] ^= 1;
    assertIdle(decodeUpdateRecord(bytes, sizeof(bytes)));
    bytes[i] ^= 1;
  }
  auto corrupt = [&](size_t index, uint8_t value) {
    UpdateRecordBlob changed;
    memcpy(changed, bytes, sizeof(bytes));
    changed[index] = value;
    am1wav::put32(changed + updateChecksumOffset, am1store::crc(changed, updateChecksumOffset));
    assertIdle(decodeUpdateRecord(changed, sizeof(changed)));
  };
  corrupt(0, 1);                         // Unknown format, even with intact CRC
  corrupt(1, 255);                       // Unknown state
  corrupt(1, uint8_t(UpdateState::Idle)); // Non-trial state with a pending sequence
  corrupt(5, 0x80); corrupt(9, 0x80);    // Sequence out of release range
  corrupt(10, 0); corrupt(13, 0x80);     // Missing or out-of-range counted sequence
  corrupt(14, 0); corrupt(14, 4);        // Orphaned sequence or count above the limit
  corrupt(updateErrorOffset, '"');        // Unsafe character
  corrupt(updateErrorOffset + 64, 'x');  // Missing NUL
  corrupt(updateErrorOffset + 3, 0);     // Hidden suffix after terminator
  assert(!validUpdateError(nullptr) && !validUpdateError("bad-Code") && validUpdateError("a_z09"));
  record.trialSequence = 0;
  assert(!encodeUpdateRecord(record, bytes));
  am1wav::put32(bytes + 2, 0);
  am1wav::put32(bytes + updateChecksumOffset, am1store::crc(bytes, updateChecksumOffset));
  assertIdle(decodeUpdateRecord(bytes, sizeof(bytes)));
  record.trialSequence = 1;
  memset(record.lastUpdateError, 'q', sizeof(record.lastUpdateError));
  assert(!encodeUpdateRecord(record, bytes));
}

void bootReconciliation() {
  const auto pending = RunningImageState::PendingVerification;
  const auto valid = RunningImageState::Valid;
  FirmwareUpdateRecord previous;
  previous.lastTrialBootFailedSequence = 6;
  const auto staged = startedTrial(previous, 9);
  const auto trial = reconcileTrialBoot(staged, 9, pending, true);
  assert(trial.updateState == UpdateState::TrialBoot && trial.trialSequence == 9);
  assertIdle(reconcileTrialBoot(trial, 9, valid, true), 6); // Reset after confirmation before NVS save.
  assertIdle(reconcileTrialBoot(trial, 9, RunningImageState::Undefined, true), 6);
  for (auto before : {trial, timedOutTrial(trial, 9, false)}) {
    const auto rolledBack = reconcileTrialBoot(before, 7, valid, true);
    assert(rolledBack.updateState == UpdateState::RolledBack && rolledBack.trialSequence == 0);
    assert(rolledBack.lastTrialBootFailedSequence == 9);
    assert(!strcmp(rolledBack.lastUpdateError, before.lastUpdateError[0] ? "self_test_timeout" : "trial_boot_failed"));
    const auto reboot = reconcileTrialBoot(rolledBack, 7, valid, true);
    assert(reboot.lastTrialBootFailedSequence == 9 && !strcmp(reboot.lastUpdateError, rolledBack.lastUpdateError));
  }
  const auto unreadable = decodeUpdateRecord(nullptr, 0);
  assertIdle(reconcileTrialBoot(unreadable, 1, RunningImageState::Undefined, true));
  assertIdle(reconcileTrialBoot(previous, 7, valid, true), 6);
  const auto recovered = reconcileTrialBoot(unreadable, 9, pending, true);
  assert(recovered.updateState == UpdateState::TrialBoot && recovered.trialSequence == 9);
}

int main() {
  trialDecisions();
  recordCodec();
  bootReconciliation();
  puts("Trial decisions, update record corruption and boot reconciliation passed");
}

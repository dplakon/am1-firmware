#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../../FirmwareTrialBoot.h"

using namespace am1;

void trialDecisions() {
  static_assert(trialWindowMilliseconds == 600000 && trialBusyGraceMilliseconds == 60000);
  constexpr auto pending = RunningImageState::PendingVerification;
  for (auto state : {RunningImageState::Undefined, RunningImageState::Valid, RunningImageState::Other}) {
    assert(decideTrialBoot(state, 1, true, true, false, false) == TrialDecision::NothingToConfirm);
    assert(decideTrialBoot(state, 660000, false, false, false, false) == TrialDecision::NothingToConfirm);
  }
  assert(decideTrialBoot(pending, 0, false, true, false, false) == TrialDecision::KeepWaiting);
  assert(decideTrialBoot(pending, 599999, true, false, false, false) == TrialDecision::KeepWaiting);
  assert(decideTrialBoot(pending, 599999, true, true, true, true) == TrialDecision::ConfirmImage);
  assert(decideTrialBoot(pending, 600000, true, true, false, false) == TrialDecision::RollBackNow);
  assert(decideTrialBoot(pending, 600000, false, false, true, false) == TrialDecision::DeferRollBack);
  assert(decideTrialBoot(pending, 659999, true, true, true, false) == TrialDecision::DeferRollBack);
  assert(decideTrialBoot(pending, 660000, true, true, true, false) == TrialDecision::RollBackNow);
  assert(decideTrialBoot(pending, 600001, false, false, false, false) == TrialDecision::RollBackNow);
  for (bool busy : {false, true}) {
    assert(decideTrialBoot(pending, 660000, true, true, busy, true) == TrialDecision::DeferRollBack);
    assert(decideTrialBoot(pending, UINT64_MAX, true, true, busy, true) == TrialDecision::DeferRollBack);
    assert(decideTrialBoot(pending, UINT64_MAX, true, true, busy, false) == TrialDecision::RollBackNow);
  }
}

void assertIdle(const FirmwareUpdateRecord& record, uint32_t previousFailure = 0) {
  assert(record.updateState == UpdateState::Idle && !record.trialSequence && !record.lastUpdateError[0]);
  assert(record.lastTrialBootFailedSequence == previousFailure);
}

void recordCodec() {
  UpdateRecordBlob bytes;
  auto record = startedTrial({}, INT32_MAX);
  record.lastTrialBootFailedSequence = 7;
  memset(record.lastUpdateError, 'z', 64);
  assert(encodeUpdateRecord(record, bytes));
  auto decoded = decodeUpdateRecord(bytes, sizeof(bytes));
  assert(decoded.updateState == record.updateState && decoded.trialSequence == record.trialSequence);
  assert(decoded.lastTrialBootFailedSequence == 7 && !strcmp(decoded.lastUpdateError, record.lastUpdateError));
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
  corrupt(0, 2);                         // Unknown format, even with intact CRC
  corrupt(1, 255);                       // Unknown state
  corrupt(1, uint8_t(UpdateState::Idle)); // Non-trial state with a pending sequence
  corrupt(5, 0x80); corrupt(9, 0x80);    // Sequence out of release range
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
  const auto trial = reconcileTrialBoot(staged, 9, pending);
  assert(trial.updateState == UpdateState::TrialBoot && trial.trialSequence == 9);
  assertIdle(reconcileTrialBoot(trial, 9, valid), 6); // Reset after confirmation before NVS save.
  assertIdle(reconcileTrialBoot(trial, 9, RunningImageState::Undefined), 6);
  for (auto before : {trial, timedOutTrial(trial, 9)}) {
    const auto rolledBack = reconcileTrialBoot(before, 7, valid);
    assert(rolledBack.updateState == UpdateState::RolledBack && rolledBack.trialSequence == 0);
    assert(rolledBack.lastTrialBootFailedSequence == 9);
    assert(!strcmp(rolledBack.lastUpdateError, before.lastUpdateError[0] ? "self_test_timeout" : "trial_boot_failed"));
    const auto reboot = reconcileTrialBoot(rolledBack, 7, valid);
    assert(reboot.lastTrialBootFailedSequence == 9 && !strcmp(reboot.lastUpdateError, rolledBack.lastUpdateError));
  }
  const auto unreadable = decodeUpdateRecord(nullptr, 0);
  assertIdle(reconcileTrialBoot(unreadable, 1, RunningImageState::Undefined));
  assertIdle(reconcileTrialBoot(previous, 7, valid), 6);
  const auto recovered = reconcileTrialBoot(unreadable, 9, pending);
  assert(recovered.updateState == UpdateState::TrialBoot && recovered.trialSequence == 9);
}

int main() {
  trialDecisions();
  recordCodec();
  bootReconciliation();
  puts("Trial decisions, update record corruption and boot reconciliation passed");
}

#pragma once
#include "Manifest.h"

namespace am1 {
// Numeric values are part of the NVS format.
enum class UpdateState : uint8_t {
  Idle = 0, Downloading = 1, Verifying = 2, TrialBoot = 3, RolledBack = 4, Failed = 5
};

constexpr const char* updateStateName(UpdateState state) {
  switch (state) {
    case UpdateState::Idle: return "idle";
    case UpdateState::Downloading: return "downloading";
    case UpdateState::Verifying: return "verifying";
    case UpdateState::TrialBoot: return "trial_boot";
    case UpdateState::RolledBack: return "rolled_back";
    case UpdateState::Failed: return "failed";
  }
  return nullptr;
}

struct FirmwareUpdateRecord {
  uint32_t trialSequence = 0;
  uint32_t lastTrialBootFailedSequence = 0;
  uint32_t offlineFailureSequence = 0;
  uint8_t offlineFailureCount = 0;
  UpdateState updateState = UpdateState::Idle;
  char lastUpdateError[65]{};
};

constexpr uint8_t maximumOfflineAttempts = 3;
constexpr char offlineSelfTestError[] = "offline_during_self_test";

constexpr uint8_t offlineFailuresFor(const FirmwareUpdateRecord& record, uint32_t sequence) {
  return sequence == record.offlineFailureSequence ? record.offlineFailureCount : 0;
}

constexpr bool isReleaseSequenceBlocked(const FirmwareUpdateRecord& record, uint32_t sequence) {
  return sequence != 0 && (sequence == record.lastTrialBootFailedSequence ||
                           offlineFailuresFor(record, sequence) >= maximumOfflineAttempts);
}

inline bool validUpdateError(const char* code) {
  if (!code) return false;
  for (size_t i = 0; i < sizeof(FirmwareUpdateRecord::lastUpdateError); ++i) {
    const char c = code[i];
    if (!c) return true; // The empty string represents JSON null.
    if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_') return false;
  }
  return false;
}

inline bool validUpdateRecord(const FirmwareUpdateRecord& record) {
  return updateStateName(record.updateState) && validUpdateError(record.lastUpdateError)
      && record.trialSequence <= INT32_MAX && record.lastTrialBootFailedSequence <= INT32_MAX
      && record.offlineFailureSequence <= INT32_MAX && record.offlineFailureCount <= maximumOfflineAttempts
      && (record.offlineFailureSequence == 0) == (record.offlineFailureCount == 0)
      && (record.updateState == UpdateState::TrialBoot) == (record.trialSequence != 0);
}

// Version, state, three little-endian sequences, offline count, zero-padded error, CRC32.
constexpr uint8_t updateRecordVersion = 2;
constexpr size_t updateErrorOffset = 15;
constexpr size_t updateChecksumOffset = updateErrorOffset + sizeof(FirmwareUpdateRecord::lastUpdateError);
using UpdateRecordBlob = uint8_t[updateChecksumOffset + 4];

inline bool encodeUpdateRecord(const FirmwareUpdateRecord& record, UpdateRecordBlob& bytes) {
  if (!validUpdateRecord(record)) return false;
  memset(bytes, 0, sizeof(bytes));
  bytes[0] = updateRecordVersion;
  bytes[1] = static_cast<uint8_t>(record.updateState);
  am1wav::put32(bytes + 2, record.trialSequence);
  am1wav::put32(bytes + 6, record.lastTrialBootFailedSequence);
  am1wav::put32(bytes + 10, record.offlineFailureSequence);
  bytes[14] = record.offlineFailureCount;
  memcpy(bytes + updateErrorOffset, record.lastUpdateError, strlen(record.lastUpdateError));
  am1wav::put32(bytes + updateChecksumOffset, am1store::crc(bytes, updateChecksumOffset));
  return true;
}

inline FirmwareUpdateRecord decodeUpdateRecord(const uint8_t* bytes, size_t size) {
  if (!bytes || size != sizeof(UpdateRecordBlob) || bytes[0] != updateRecordVersion ||
      am1wav::u32(bytes + updateChecksumOffset) != am1store::crc(bytes, updateChecksumOffset)) return {};
  FirmwareUpdateRecord record;
  record.updateState = static_cast<UpdateState>(bytes[1]);
  record.trialSequence = am1wav::u32(bytes + 2);
  record.lastTrialBootFailedSequence = am1wav::u32(bytes + 6);
  record.offlineFailureSequence = am1wav::u32(bytes + 10);
  record.offlineFailureCount = bytes[14];
  memcpy(record.lastUpdateError, bytes + updateErrorOffset, sizeof(record.lastUpdateError));
  if (!validUpdateRecord(record)) return {};
  for (size_t i = strlen(record.lastUpdateError) + 1; i < sizeof(record.lastUpdateError); ++i)
    if (record.lastUpdateError[i]) return {};
  return record;
}
}

#pragma once
#include <Preferences.h>
#include "FirmwareTrialBoot.h"

namespace am1 {
inline void logUpdate(const char* event, uint32_t sequence, const char* reason, const char* requestId = "") {
  Serial.printf("[OTA] {\"event\":\"%s\",\"sequence\":%lu,\"reason\":\"%s\",\"request_id\":\"%s\"}\n",
                event, static_cast<unsigned long>(sequence), reason, requestId);
}

inline void logRollback(const char* event, const FirmwareUpdateRecord& record, uint32_t sequence,
                        const char* reason, const char* failureClass, const char* requestId = "") {
  unsigned attempt = offlineFailuresFor(record, sequence);
  if (strcmp(record.lastUpdateError, offlineSelfTestError) && attempt < maximumOfflineAttempts) ++attempt;
  Serial.printf("[OTA] {\"event\":\"%s\",\"sequence\":%lu,\"reason\":\"%s\",\"failure_class\":\"%s\","
                "\"attempt\":%u,\"max_attempts\":%u,\"request_id\":\"%s\"}\n",
                event, static_cast<unsigned long>(sequence), reason, failureClass,
                attempt, unsigned(maximumOfflineAttempts), requestId);
}

// Main task only. One NVS put commits the entire record.
class FirmwareUpdateStore {
  FirmwareUpdateRecord current;
  bool recordReadable=true;
  const bool logStagingWrites;
  static constexpr const char* storageNamespace = "am1-ota";
  static constexpr const char* recordKey = "record";

  static bool save(const FirmwareUpdateRecord& next) {
    UpdateRecordBlob encoded, readBack;
    if (!encodeUpdateRecord(next, encoded)) return false;
    Preferences storage;
    if (!storage.begin(storageNamespace, false)) return false;
    const bool verified = storage.putBytes(recordKey, encoded, sizeof(encoded)) == sizeof(encoded)
        && storage.getBytesLength(recordKey) == sizeof(readBack)
        && storage.getBytes(recordKey, readBack, sizeof(readBack)) == sizeof(readBack)
        && memcmp(readBack, encoded, sizeof(encoded)) == 0;
    storage.end();
    return verified;
  }

  bool saveStep(const FirmwareUpdateRecord& next, uint32_t sequence, const char* reason) {
    if(!recordReadable)return false;
    // A manifest request can fail before the server identifies a sequence.
    if ((!sequence && next.updateState != UpdateState::Failed) || sequence > INT32_MAX) return false;
    if (isReleaseSequenceBlocked(current, sequence) && next.updateState != UpdateState::Failed) return false;
    // A repeated staging call can reuse the marker already verified for F4.
    if (next.updateState == UpdateState::TrialBoot && current.trialSequence == sequence && !current.lastUpdateError[0])
      return true;
    // Switching the boot partition can itself fail after F4 staged the trial.
    if (current.trialSequence && !(next.updateState == UpdateState::Failed && sequence == current.trialSequence))
      return false;
    if (!save(next)) {
      strcpy(current.lastUpdateError, "record_write_failed");
      logUpdate("record_write_failed", sequence, reason);
      return false;
    }
    current = next;
    if (logStagingWrites) logUpdate(updateStateName(next.updateState), sequence, reason);
    return true;
  }

public:
  explicit FirmwareUpdateStore(bool logStagingWrites = true) : logStagingWrites(logStagingWrites) {}
  const FirmwareUpdateRecord& record() const { return current; }

  bool readable() const {return recordReadable;}
  void load() {
    current = {};
    Preferences storage;
    // Opening read/write creates the namespace on a genuinely fresh Box.
    // Preserve a malformed record for service instead of losing suppression.
    recordReadable=storage.begin(storageNamespace,false);
    if(recordReadable && storage.isKey(recordKey)) {
      UpdateRecordBlob bytes{}, canonical{};
      const auto length=storage.getBytes(recordKey,bytes,sizeof(bytes));
      current=decodeUpdateRecord(bytes,length);
      recordReadable=length==sizeof(bytes) && encodeUpdateRecord(current,canonical)
                     && !memcmp(bytes,canonical,sizeof(bytes));
    }
    storage.end();
    if(!recordReadable){
      current.updateState=UpdateState::Failed;
      current.lastTrialBootFailedSequence=INT32_MAX;
      strcpy(current.lastUpdateError,"update_record_unreadable");
    }
  }

  // A bootloader transition is already fact. Publish it to health and F2 even
  // if NVS is unavailable; the previous trial marker permits recovery on boot.
  void applyBootRecord(const FirmwareUpdateRecord& next, uint32_t sequence, const char* reason,
                       const char* requestId = "") {
    if(!recordReadable)return;
    current = next;
    if (save(next)) return;
    if (!current.lastUpdateError[0]) strcpy(current.lastUpdateError, "record_write_failed");
    logUpdate("record_write_failed", sequence, reason, requestId);
  }

  // F4 must receive true before switching the boot partition.
  bool recordTrialAboutToStart(uint32_t sequence) {
    return saveStep(startedTrial(current, sequence), sequence, "boot_partition_switch_pending");
  }
  bool recordDownloading(uint32_t sequence) {
    return saveStep(updateInState(current, UpdateState::Downloading), sequence, "download_started");
  }
  bool recordVerifying(uint32_t sequence) {
    return saveStep(updateInState(current, UpdateState::Verifying), sequence, "verification_started");
  }
  bool recordFailed(uint32_t sequence, const char* code) {
    if (!validUpdateError(code) || !code[0]) return false;
    auto next = updateInState(current, UpdateState::Failed);
    strcpy(next.lastUpdateError, code);
    return saveStep(next, sequence, code);
  }
};
}

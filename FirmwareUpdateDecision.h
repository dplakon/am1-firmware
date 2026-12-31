#pragma once
#include "FirmwareUpdateRecord.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace am1 {
constexpr size_t firmwareTargetCapacity = 65; // Includes the terminating null.

struct OfferedFirmwareRelease {
  bool offered = false;
  char target[firmwareTargetCapacity]{};
  uint32_t sequence = 0;
  uint32_t imageLength = 0;
};

struct RunningFirmwareRelease {
  char target[firmwareTargetCapacity]{};
  uint32_t sequence = 0;
  uint32_t applicationSlotBytes = 0;
};

struct BoxActivity {
  bool recording = false;
  bool playingAudio = false;
  bool transferringMessage = false;
  bool committingOrDeletingOnCard = false;
  bool exportingOverUsb = false;
  bool updateAlreadyInProgress = false;
};

constexpr bool firmwareManifestCheckBusy(const BoxActivity& activity) {
  return activity.recording || activity.playingAudio || activity.transferringMessage ||
      activity.committingOrDeletingOnCard || activity.exportingOverUsb;
}

constexpr bool firmwareUpdateBusy(const BoxActivity& activity) {
  return firmwareManifestCheckBusy(activity) || activity.updateAlreadyInProgress;
}

struct UpdateAttemptHistory {
  uint32_t consecutiveDownloadFailures = 0;
  uint32_t millisecondsSinceLastFailure = 0;
};

enum class FirmwareUpdateDecision {
  NoReleaseOffered, AlreadyRunningThisOrNewer, OfferedForOtherTarget, ImageLargerThanSlot,
  WithheldAfterFailedTrialBoot, DeferredBoxIsBusy, WaitingForRetryBackoff, DownloadAndInstall
};

constexpr uint32_t firmwareUpdateRetryDelayMilliseconds(uint32_t consecutiveDownloadFailures) {
  constexpr uint32_t minute = 60000;
  if (consecutiveDownloadFailures == 0) return 0;
  if (consecutiveDownloadFailures >= 7) return 60 * minute;
  return minute << (consecutiveDownloadFailures - 1);
}

inline FirmwareUpdateDecision decideFirmwareUpdate(const OfferedFirmwareRelease& offered,
                                                  const RunningFirmwareRelease& running,
                                                  const BoxActivity& activity,
                                                  const FirmwareUpdateRecord& update,
                                                  const UpdateAttemptHistory& history = {}) {
  using Decision = FirmwareUpdateDecision;
  // Check presence, target, sequence, size and failed trial before activity, then retry backoff.
  if (!offered.offered) return Decision::NoReleaseOffered;
  if (!running.target[0] || !memchr(running.target, '\0', sizeof(running.target)) ||
      strncmp(running.target, offered.target, sizeof(running.target)) != 0)
    return Decision::OfferedForOtherTarget;
  if (offered.sequence <= running.sequence) return Decision::AlreadyRunningThisOrNewer;
  if (offered.imageLength > running.applicationSlotBytes) return Decision::ImageLargerThanSlot;
  if (isReleaseSequenceBlocked(update, offered.sequence)) return Decision::WithheldAfterFailedTrialBoot;
  if (firmwareUpdateBusy(activity))
    return Decision::DeferredBoxIsBusy;
  if (history.millisecondsSinceLastFailure < firmwareUpdateRetryDelayMilliseconds(history.consecutiveDownloadFailures))
    return Decision::WaitingForRetryBackoff;
  return Decision::DownloadAndInstall;
}

constexpr uint32_t nextFirmwareCheckDelayMilliseconds(bool isFirstCheckAfterBoot, double randomUnitInterval) {
  constexpr uint32_t minute = 60000;
  const uint32_t earliest = isFirstCheckAfterBoot ? minute : (6 * 60 - 30) * minute;
  const uint32_t latest = isFirstCheckAfterBoot ? 3 * minute : (6 * 60 + 30) * minute;
  if (!(randomUnitInterval > 0.0)) return earliest; // Also bounds NaN before integer conversion.
  if (randomUnitInterval >= 1.0) return latest;
  return earliest + static_cast<uint32_t>(randomUnitInterval * (latest - earliest));
}

constexpr const char* firmwareUpdateDecisionName(FirmwareUpdateDecision decision) {
  using Decision = FirmwareUpdateDecision;
  switch (decision) {
    case Decision::NoReleaseOffered: return "no_release_offered";
    case Decision::AlreadyRunningThisOrNewer: return "already_running_this_or_newer";
    case Decision::OfferedForOtherTarget: return "offered_for_other_target";
    case Decision::ImageLargerThanSlot: return "image_larger_than_slot";
    case Decision::WithheldAfterFailedTrialBoot: return "withheld_after_failed_trial_boot";
    case Decision::DeferredBoxIsBusy: return "deferred_box_is_busy";
    case Decision::WaitingForRetryBackoff: return "waiting_for_retry_backoff";
    case Decision::DownloadAndInstall: return "download_and_install";
  }
  return "unknown";
}
}

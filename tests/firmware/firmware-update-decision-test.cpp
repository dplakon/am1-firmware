#include "../../FirmwareUpdateDecision.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>

using namespace am1;
using Decision = FirmwareUpdateDecision;

constexpr RunningFirmwareRelease running{"test-feather", 1, 4096};
constexpr OfferedFirmwareRelease nextRelease{true, "test-feather", 2, 4096};

void decisionPrecedence() {
  const BoxActivity recording{true};
  FirmwareUpdateRecord record;
  record.lastTrialBootFailedSequence = 2;
  UpdateAttemptHistory history{1, 0};
  OfferedFirmwareRelease offer{false, "other-feather", 1, 4097};
  assert(decideFirmwareUpdate(offer, running, recording, record, history) == Decision::NoReleaseOffered);
  offer.offered = true;
  assert(decideFirmwareUpdate(offer, running, recording, record, history) == Decision::OfferedForOtherTarget);
  std::strcpy(offer.target, running.target);
  assert(decideFirmwareUpdate(offer, running, recording, record, history) == Decision::AlreadyRunningThisOrNewer);
  offer.sequence = 2;
  assert(decideFirmwareUpdate(offer, running, recording, record, history) == Decision::ImageLargerThanSlot);
  offer.imageLength = running.applicationSlotBytes;
  assert(decideFirmwareUpdate(offer, running, recording, record, history) == Decision::WithheldAfterFailedTrialBoot);
  assert(decideFirmwareUpdate(offer, running, {}, {}) == Decision::DownloadAndInstall);
  ++offer.sequence;
  assert(decideFirmwareUpdate(offer, running, recording, record, history) == Decision::DeferredBoxIsBusy);
  assert(decideFirmwareUpdate(offer, running, {}, record, history) == Decision::WaitingForRetryBackoff);
  history.millisecondsSinceLastFailure = 60000;
  assert(decideFirmwareUpdate(offer, running, {}, record, history) == Decision::DownloadAndInstall);
}

void sequenceBoundaries() {
  auto offer = nextRelease;
  offer.sequence = 0;
  assert(decideFirmwareUpdate(offer, running, {}, {}) == Decision::AlreadyRunningThisOrNewer);
  offer.sequence = 2147483647;
  assert(decideFirmwareUpdate(offer, running, {}, {}) == Decision::DownloadAndInstall);
  offer.sequence = UINT32_MAX;
  assert(decideFirmwareUpdate(offer, running, {}, {}) == Decision::DownloadAndInstall);
  auto newestRunning = running;
  newestRunning.sequence = UINT32_MAX;
  assert(decideFirmwareUpdate(nextRelease, newestRunning, {}, {}) == Decision::AlreadyRunningThisOrNewer);
}

void failedTrialWaitsForANewerRelease() {
  auto offer = nextRelease;
  FirmwareUpdateRecord failedTrial;
  failedTrial.lastTrialBootFailedSequence = offer.sequence + 1;
  assert(decideFirmwareUpdate(offer,running,{},failedTrial)==Decision::WithheldAfterFailedTrialBoot);
  failedTrial.lastTrialBootFailedSequence = offer.sequence;
  assert(decideFirmwareUpdate(offer, running, {}, failedTrial) == Decision::WithheldAfterFailedTrialBoot);
  ++offer.sequence;
  assert(decideFirmwareUpdate(offer, running, {}, failedTrial) == Decision::DownloadAndInstall);
  failedTrial.offlineFailureSequence = offer.sequence;
  for (uint8_t count = 1; count <= 3; ++count) {
    failedTrial.offlineFailureCount = count;
    assert(isReleaseSequenceBlocked(failedTrial, nextRelease.sequence));
    assert(decideFirmwareUpdate(offer, running, {}, failedTrial) ==
           (count == 3 ? Decision::WithheldAfterFailedTrialBoot : Decision::DownloadAndInstall));
  }
}

void boundedTargetNames() {
  auto offer = nextRelease;
  auto box = running;
  std::memset(offer.target, 'x', sizeof(offer.target));
  std::memset(box.target, 'x', sizeof(box.target));
  assert(decideFirmwareUpdate(offer, box, {}, {}) == Decision::OfferedForOtherTarget);
  box.target[sizeof(box.target) - 1] = '\0';
  assert(decideFirmwareUpdate(offer, box, {}, {}) == Decision::OfferedForOtherTarget);
  offer.target[sizeof(offer.target) - 1] = '\0';
  assert(decideFirmwareUpdate(offer, box, {}, {}) == Decision::DownloadAndInstall);
  offer.target[0] = box.target[0] = '\0';
  assert(decideFirmwareUpdate(offer, box, {}, {}) == Decision::OfferedForOtherTarget);
}

void eachActivityDefersAnUpdate() {
  constexpr bool BoxActivity::* busyFlags[] = {
    &BoxActivity::recording, &BoxActivity::playingAudio, &BoxActivity::transferringMessage,
    &BoxActivity::committingOrDeletingOnCard, &BoxActivity::exportingOverUsb, &BoxActivity::updateAlreadyInProgress
  };
  for (auto flag : busyFlags) {
    BoxActivity activity{};
    activity.*flag = true;
    assert(decideFirmwareUpdate(nextRelease, running, activity, {}) == Decision::DeferredBoxIsBusy);
  }
}

void downloadRetryBoundaries() {
  constexpr struct { uint32_t failures, delayMilliseconds; } cases[] = {
    {0, 0}, {1, 60000}, {2, 120000}, {3, 240000}, {4, 480000}, {5, 960000},
    {6, 1920000}, {7, 3600000}, {100, 3600000}, {UINT32_MAX, 3600000}
  };
  for (const auto& sample : cases) {
    assert(firmwareUpdateRetryDelayMilliseconds(sample.failures) == sample.delayMilliseconds);
    UpdateAttemptHistory history{sample.failures, sample.delayMilliseconds};
    assert(decideFirmwareUpdate(nextRelease, running, {}, {}, history) == Decision::DownloadAndInstall);
    if (sample.delayMilliseconds > 0) {
      --history.millisecondsSinceLastFailure;
      assert(decideFirmwareUpdate(nextRelease, running, {}, {}, history) == Decision::WaitingForRetryBackoff);
    }
  }
}

void checkSchedule() {
  constexpr struct { double random; uint32_t first, subsequent; } cases[] = {
    {-1, 60000, 19800000}, {0, 60000, 19800000}, {0.5, 120000, 21600000},
    {1, 180000, 23400000}, {2, 180000, 23400000},
    {std::numeric_limits<double>::quiet_NaN(), 60000, 19800000}
  };
  for (const auto& sample : cases) {
    assert(nextFirmwareCheckDelayMilliseconds(true, sample.random) == sample.first);
    assert(nextFirmwareCheckDelayMilliseconds(false, sample.random) == sample.subsequent);
  }
}

void stableLogNames() {
  constexpr struct { Decision decision; const char* name; } cases[] = {
    {Decision::NoReleaseOffered, "no_release_offered"},
    {Decision::AlreadyRunningThisOrNewer, "already_running_this_or_newer"},
    {Decision::OfferedForOtherTarget, "offered_for_other_target"},
    {Decision::ImageLargerThanSlot, "image_larger_than_slot"},
    {Decision::WithheldAfterFailedTrialBoot, "withheld_after_failed_trial_boot"},
    {Decision::DeferredBoxIsBusy, "deferred_box_is_busy"},
    {Decision::WaitingForRetryBackoff, "waiting_for_retry_backoff"},
    {Decision::DownloadAndInstall, "download_and_install"}
  };
  for (const auto& sample : cases)
    assert(std::strcmp(firmwareUpdateDecisionName(sample.decision), sample.name) == 0);
}

int main() {
  decisionPrecedence();
  sequenceBoundaries();
  failedTrialWaitsForANewerRelease();
  boundedTargetNames();
  eachActivityDefersAnUpdate();
  downloadRetryBoundaries();
  checkSchedule();
  stableLogNames();
  std::puts("Firmware update decisions, retry delays, check schedule and log names passed");
}

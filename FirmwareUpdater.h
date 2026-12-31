#pragma once
#include "FirmwareHttp.h"
#include "FirmwareTrialBoot.h"
#include "FirmwareImageDigestCheck.h"
#include "FirmwareSignature.h"
#include "FirmwareUpdateDecision.h"
#include <optional>

namespace am1firmware {
enum class InstallerState { Idle, CheckingManifest, Downloading, Verifying, ReadyToReboot, Failed, Deferred, WaitingToRetry };
constexpr const char* installerStateName(InstallerState state) {
  using State = InstallerState;
  switch (state) {
    case State::Idle: return "idle";
    case State::CheckingManifest: return "checking_manifest";
    case State::Downloading: return "downloading";
    case State::Verifying: return "verifying";
    case State::ReadyToReboot: return "ready_to_reboot";
    case State::Failed: return "failed";
    case State::Deferred: return "deferred";
    case State::WaitingToRetry: return "waiting_to_retry";
  }
  return "";
}

constexpr am1::TrialSyncEvidence trialManifestEvidence(ExchangeResult result, unsigned status, bool verifiedOffer) {
  using Evidence = am1::TrialSyncEvidence;
  if (status && (status < 200 || status >= 300)) return Evidence::ServerRejected;
  if (result == ExchangeResult::Interrupted) return Evidence::NoResponse;
  if (result == ExchangeResult::Complete && (status == 204 || (status == 200 && verifiedOffer)))
    return Evidence::Succeeded;
  return Evidence::Inconclusive;
}

template<class Transport, class Sha256, class Store, class Device>
class FirmwareUpdater {
  using State = InstallerState;
  Store& store;
  Device& device;
  const am1::RunningFirmwareRelease running;
  const TrustedFirmwareSigningKeys keys;
  FirmwareHttp<Transport> http;
  State state = State::Idle;
  uint32_t scheduledAt = 0, delayUntilCheck = 0, failedAt = 0, failures = 0;
  char requestId[37]{}, envelopeBytes[manifestEnvelopeCapacity];
  size_t envelopeLength = 0;
  FirmwareOfferEnvelope envelope;
  FirmwareReleaseManifest release{};
  std::optional<FirmwareImageDigestCheck<Sha256>> digest;
  FirmwareRange range;
  uint32_t written = 0, responseOffset = 0, writerProgressAt = 0;

  void transition(State next, const char* reason) {
    state = next;
    device.log(installerStateName(next), requestId, envelope.releaseId, release.sequence,
               range.first / firmwareChunkBytes, reason);
  }

  void schedule(uint32_t now, bool first = false) {
    scheduledAt = now;
    delayUntilCheck = am1::nextFirmwareCheckDelayMilliseconds(first, device.randomUnit());
  }

  void clearSession() {
    http.cancel();
    if (digest) device.abort();
    digest.reset();
    envelope = {};
    release = {};
    range = {};
    requestId[0] = 0;
    written = failures = 0;
  }

  void fail(uint32_t now, const char* reason) {
    store.recordFailed(release.sequence, reason);
    transition(State::Failed, reason);
    clearSession();
    schedule(now);
  }

  void interrupted(uint32_t now, const char* reason) {
    if (!store.recordFailed(release.sequence, reason)) { fail(now, "record_write_failed"); return; }
    waitForRetry(now, reason);
  }

  void waitForRetry(uint32_t now, const char* reason) {
    failedAt = now;
    if (failures < 7) ++failures; // F2's delay is saturated beyond this point.
    transition(State::WaitingToRetry, reason);
  }

  const char* readBody(uint8_t* bytes, size_t length) {
    if (!digest) {
      if (length > sizeof(envelopeBytes) - envelopeLength) return "manifest_too_large";
      memcpy(envelopeBytes + envelopeLength, bytes, length);
      envelopeLength += length;
      return nullptr;
    }
    // Update.write is append-only. Re-fetch the full interrupted Range, but
    // feed only its unwritten suffix to both the open flash writer and SHA.
    const size_t replay = std::min<size_t>(written - responseOffset, length);
    responseOffset += length;
    bytes += replay;
    length -= replay;
    if (!length) return nullptr;
    if (!device.write(bytes, length)) return "flash_write_failed";
    if (digest->update(bytes, length) != FirmwareImageStatus::InProgress) return "image_hash_failed";
    written += length;
    return nullptr;
  }

  am1::FirmwareUpdateDecision decision(const am1::BoxActivity& activity, uint32_t now) const {
    am1::OfferedFirmwareRelease offer{};
    offer.offered = true;
    memcpy(offer.target, release.target.data(), release.target.size());
    offer.sequence = release.sequence;
    offer.imageLength = release.imageLength;
    return am1::decideFirmwareUpdate(offer, running, activity, store.record(), {failures, now - failedAt});
  }

  const char* manifestValidationError() {
    if (!envelope.read({envelopeBytes, envelopeBytes + envelopeLength})) {
      envelope.releaseId[0] = 0;
      return "invalid_manifest_envelope";
    }
    const auto* bytes = reinterpret_cast<const uint8_t*>(envelope.manifest);
    const size_t length = strlen(envelope.manifest);
    const auto parsed = parseFirmwareReleaseManifest(bytes, length);
    if (const auto* rejection = std::get_if<FirmwareManifestRejection>(&parsed)) {
      return rejectionName(*rejection);
    }
    release = std::get<FirmwareReleaseManifest>(parsed);
    const auto signature = verifyFirmwareReleaseSignature(bytes, length, envelope.signature, keys);
    const auto* status = std::get_if<FirmwareSignatureStatus>(&signature);
    if (!status || *status != FirmwareSignatureStatus::Verified) {
      return status && *status == FirmwareSignatureStatus::UnknownKeyId ? "unknown_signing_key" : "manifest_signature_invalid";
    }
    return nullptr;
  }

  void acceptManifest(uint32_t now, const am1::BoxActivity& activity) {
    if (const char* reason = manifestValidationError()) {
      fail(now, reason);
      return;
    }
    const auto permission = decision(activity, now);
    if (permission != am1::FirmwareUpdateDecision::DownloadAndInstall) {
      fail(now, am1::firmwareUpdateDecisionName(permission));
      return;
    }
    if (!store.recordDownloading(release.sequence)) { fail(now, "record_write_failed"); return; }
    writerProgressAt = now;
    digest.emplace(release);
    if (!device.begin(release.imageLength)) { fail(now, "flash_begin_failed"); return; }
    transition(State::Downloading, "download_started");
  }

  ExchangeResult startRequest(uint32_t now, const char* box, const char* secret) {
    device.newRequestId(requestId);
    if (digest) {
      range = {range.first, std::min(firmwareChunkBytes, release.imageLength - range.first), release.imageLength};
      responseOffset = range.first;
      transition(State::Downloading, "range_requested");
    } else {
      envelopeLength = 0;
      transition(State::CheckingManifest, "manifest_requested");
    }
    return http.begin(now, box, secret, requestId, running.target, running.sequence, envelope.releaseId, range);
  }

  using TrialObserver = void (*)(am1::TrialSyncObservation);

  // A trial owns the boot record. Never stage another image or persist a
  // download failure while using the manifest as a connectivity check.
  void finishTrialManifestCheck(uint32_t now, ExchangeResult result, TrialObserver observeTrial) {
    const auto status = http.response.status;
    const char* error = result == ExchangeResult::Complete ? nullptr : http.error;
    if (result == ExchangeResult::Complete && status == 200) error = manifestValidationError();
    const auto evidence = trialManifestEvidence(result, status, !error);
    observeTrial({evidence, requestId});
    if (result == ExchangeResult::Interrupted) return waitForRetry(now, error);
    transition(State::Idle, error ? error : "trial_manifest_verified");
    clearSession();
    schedule(now);
  }

  void completeRequest(uint32_t now, const am1::BoxActivity& activity) {
    failures = 0;
    if (!digest) {
      if (http.response.status == 204) {
        transition(State::Idle, "no_release_offered");
        clearSession();
        schedule(now);
      } else acceptManifest(now, activity);
    } else if (written == release.imageLength) {
      if (!store.recordVerifying(release.sequence)) { fail(now, "record_write_failed"); return; }
      transition(State::Verifying, "image_received");
    } else {
      range.first += range.length; // Yield TLS to app/inbox before the next range.
      requestId[0] = 0;
    }
  }

  void verifyAndSelect(uint32_t now) {
    const auto status = digest->finish();
    if (status != FirmwareImageStatus::Matches) {
      const char* reason = status == FirmwareImageStatus::DigestMismatch ? "image_digest_mismatch"
                         : status == FirmwareImageStatus::CryptoFailure ? "image_hash_failed" : "image_length_mismatch";
      fail(now, reason);
      return;
    }
    if (!store.recordTrialAboutToStart(release.sequence)) { fail(now, "trial_record_failed"); return; }
    if (!device.selectBootPartition()) { fail(now, "boot_partition_failed"); return; }
    transition(State::ReadyToReboot, "boot_partition_selected");
  }

public:
  FirmwareUpdater(Store& store, Device& device, am1::RunningFirmwareRelease running,
                  TrustedFirmwareSigningKeys keys = productionFirmwareSigningKeys)
      : store(store), device(device), running(running), keys(keys) {}

  bool ownsConnection() const { return http.active(); }
  State currentState() const { return state; }
  void begin(uint32_t now) {
    const auto previous = store.record().updateState;
    if (previous == am1::UpdateState::Downloading || previous == am1::UpdateState::Verifying)
      fail(now, "download_interrupted"); // No live Update session survived the reset.
    schedule(now, true);
  }

  void releaseForRecording(uint32_t now) {
    if (digest && state != State::ReadyToReboot) fail(now, "recording_requested");
  }

  void suspend() {
    if (state == State::CheckingManifest || state == State::Downloading || state == State::Verifying) {
      http.cancel();
      transition(State::Deferred, "box_busy");
    }
  }

  void service(uint32_t now, const am1::BoxActivity& activity, bool online, bool connectionAvailable,
               const char* box, const char* secret, TrialObserver observeTrial = nullptr) {
    if (state == State::ReadyToReboot) return;
    if ((state == State::Idle || state == State::Failed) && now - scheduledAt < delayUntilCheck) return;
    if (digest && now - writerProgressAt >= 5 * 60000) {
      fail(now, "writer_timeout");
      return;
    }
    const bool checkingTrial = activity.updateAlreadyInProgress && observeTrial && !digest;
    if (!online) {
      if (!http.active()) return;
      http.cancel();
      if (checkingTrial) return waitForRetry(now, "connection_lost");
      return interrupted(now, "connection_lost");
    }
    const bool busy = checkingTrial ? am1::firmwareManifestCheckBusy(activity) : am1::firmwareUpdateBusy(activity);
    if (!secret[0] || !connectionAvailable || busy) { suspend(); return; }
    if (failures && now - failedAt < am1::firmwareUpdateRetryDelayMilliseconds(failures)) return;
    if (digest && written == release.imageLength) { verifyAndSelect(now); return; }
    ExchangeResult result;
    if (!http.active()) {
      if (digest) {
        const auto permission = decision(activity, now);
        if (permission != am1::FirmwareUpdateDecision::DownloadAndInstall) {
          fail(now, am1::firmwareUpdateDecisionName(permission));
          return;
        }
        if (state == State::WaitingToRetry && !store.recordDownloading(release.sequence)) {
          fail(now, "record_write_failed");
          return;
        }
      }
      result = startRequest(now, box, secret);
      if (checkingTrial && result == ExchangeResult::Pending)
        observeTrial({am1::TrialSyncEvidence::NoResponse, requestId});
    } else {
      const auto before = written;
      result = http.poll(now, range, release.imageSha256,
                         [this](uint8_t* bytes, size_t count) { return readBody(bytes, count); });
      if (written != before) writerProgressAt = now;
    }
    if (result == ExchangeResult::Pending) return;
    if (checkingTrial) return finishTrialManifestCheck(now, result, observeTrial);
    if (result == ExchangeResult::Complete) completeRequest(now, activity);
    if (result == ExchangeResult::Rejected) fail(now, http.error);
    if (result == ExchangeResult::Interrupted) interrupted(now, http.error);
  }
};
} // namespace am1firmware

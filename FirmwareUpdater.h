#pragma once
#include "FirmwareHttp.h"
#include "NetworkMemory.h"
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
    if (digest) {
      networkMemory::Operation releaseWriter;
      releaseWriter.start("firmware_range");
      releaseWriter.record("abort_writer","before");
      device.abort();
      releaseWriter.record("abort_writer","after");
    }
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

  void acceptManifest(uint32_t now, const am1::BoxActivity& activity) {
    if (!envelope.read({envelopeBytes, envelopeBytes + envelopeLength})) {
      envelope.releaseId[0] = 0;
      fail(now, "invalid_manifest_envelope");
      return;
    }
    const auto* bytes = reinterpret_cast<const uint8_t*>(envelope.manifest);
    const size_t length = strlen(envelope.manifest);
    const auto parsed = parseFirmwareReleaseManifest(bytes, length);
    if (const auto* rejection = std::get_if<FirmwareManifestRejection>(&parsed)) {
      fail(now, rejectionName(*rejection));
      return;
    }
    release = std::get<FirmwareReleaseManifest>(parsed);
    networkMemory::Operation verification;
    verification.start("firmware_manifest");
    verification.record("signature","before");
    const auto signature = verifyFirmwareReleaseSignature(bytes, length, envelope.signature, keys);
    const auto* status = std::get_if<FirmwareSignatureStatus>(&signature);
    verification.record("signature","after",status && *status == FirmwareSignatureStatus::Verified ? "" : "signature_failed");
    if (!status || *status != FirmwareSignatureStatus::Verified) {
      fail(now, status && *status == FirmwareSignatureStatus::UnknownKeyId ? "unknown_signing_key" : "manifest_signature_invalid");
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
    verification.record("open_writer","before");
    const bool opened = device.begin(release.imageLength);
    verification.record("open_writer","after",opened ? "" : "flash_begin_failed");
    if (!opened) { fail(now, "flash_begin_failed"); return; }
    transition(State::Downloading, "download_started");
  }

  void startRequest(uint32_t now, const char* box, const char* secret) {
    device.newRequestId(requestId);
    if (digest) {
      range = {range.first, std::min(firmwareChunkBytes, release.imageLength - range.first), release.imageLength};
      responseOffset = range.first;
      transition(State::Downloading, "range_requested");
    } else {
      envelopeLength = 0;
      transition(State::CheckingManifest, "manifest_requested");
    }
    const auto result = http.begin(now, box, secret, requestId, running.target, running.sequence, envelope.releaseId, range);
    if (result == ExchangeResult::Interrupted) interrupted(now, http.error);
    if (result == ExchangeResult::Rejected) fail(now, http.error);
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
    networkMemory::Operation selection;
    selection.start("firmware_range");
    selection.record("finish_writer","before");
    const bool selected = device.selectBootPartition();
    selection.record("finish_writer","after",selected ? "" : "boot_partition_failed");
    if (!selected) { fail(now, "boot_partition_failed"); return; }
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
               const char* box, const char* secret) {
    if (state == State::ReadyToReboot) return;
    if ((state == State::Idle || state == State::Failed) && now - scheduledAt < delayUntilCheck) return;
    if (digest && now - writerProgressAt >= 5 * 60000) {
      fail(now, "writer_timeout");
      return;
    }
    if (!online) {
      if (http.active()) { http.cancel(); interrupted(now, "connection_lost"); }
      return;
    }
    if (!secret[0] || !connectionAvailable || am1::firmwareUpdateBusy(activity)) { suspend(); return; }
    if (failures && now - failedAt < am1::firmwareUpdateRetryDelayMilliseconds(failures)) return;
    if (digest && written == release.imageLength) { verifyAndSelect(now); return; }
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
      startRequest(now, box, secret);
      return;
    }
    const auto before = written;
    const auto result = http.poll(now, range, release.imageSha256,
                                 [this](uint8_t* bytes, size_t count) { return readBody(bytes, count); });
    if (written != before) writerProgressAt = now;
    if (result == ExchangeResult::Complete) completeRequest(now, activity);
    if (result == ExchangeResult::Rejected) fail(now, http.error);
    if (result == ExchangeResult::Interrupted) interrupted(now, http.error);
  }
};
} // namespace am1firmware

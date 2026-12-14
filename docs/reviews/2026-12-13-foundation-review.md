# AM-1 firmware foundation review · December 13, 2026

| Section | P0 | P1 | P2 | P3 | Total |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1. Separation of concerns | 0 | 2 | 0 | 0 | 2 |
| 2. Clean architecture and shortcuts | 0 | 0 | 1 | 1 | 2 |
| 3. Security | 3 | 3 | 0 | 0 | 6 |
| 4. Duplicate or overly complicated machinery | 0 | 1 | 1 | 0 | 2 |
| 5. Toolchain and libraries | 0 | 0 | 2 | 0 | 2 |
| 6. Robustness and scalability | 3 | 2 | 3 | 0 | 8 |
| 7. Test gaps, documentation and reproducibility | 0 | 3 | 1 | 0 | 4 |
| **Total** | **6** | **11** | **8** | **1** | **26** |

## Top 10 overall

| Rank | Priority | Finding | Consequence |
| ---: | --- | --- | --- |
| 1 | P0 | [R1 · A missing migration marker truncates history](#r1) | Confirmed with the real storage class on the simulated card. |
| 2 | P0 | [S1 · Flash holds reusable credentials in plaintext](#s1) | Physical disclosure can compromise the Box and the household Wi-Fi credential. |
| 3 | P0 | [S2 · Local conversations survive reassignment](#s2) | A later household can browse an earlier household's archive. |
| 4 | P0 | [R2 · Core startup can erase the shared NVS partition](#r2) | Identity, link, Wi-Fi and OTA retry history can disappear together. |
| 5 | P0 | [S3 · The shipping USB console exposes pairing and controls](#s3) | An attached host can see a live claim code or act on recordings. |
| 6 | P0 | [R3 · Trial rollback can interrupt a recording](#r3) | The rollback deadline can arrive before the WAV and draft are committed. |
| 7 | P1 | [Q1 · A rejected app exchange can pass the OTA self-test](#q1) | A build can lose automatic rollback while its operational protocol is broken. |
| 8 | P1 | [S4 · The shipping image trusts no OTA signer](#s4) | A Box shipped this way needs physical service to bootstrap field updates. |
| 9 | P1 | [A2 · Config ACK can precede a usable contact list](#a2) | The server can see success while a newly approved person is unavailable. |
| 10 | P1 | [Q2 · Release checks do not bind the binary to its target and sequence](#q2) | A valid signature can attest to a packaging mistake. |

Reviewed commit `74c72d6b2e0ebc233170f15ffd93bf8245b1e275`. P0 identifies a security exposure or data-loss path to close before customer devices. P1 identifies a costly foundation or release problem. P2 and P3 cover near-term improvements and lower-priority cleanup. Findings marked **needs Lara decision** identify a choice for the engineering lead.

## 1. Separation of concerns

**A1 · P1 · Resource ownership is decided in several places.** A control event cancels both app and firmware work, alert playback has its own cancellation path, and the loop independently constructs permissions for inbox, app, Wi-Fi and OTA. Trial rollback has another definition of “busy.” Adding one SD writer or audio mode requires updating all of them. **needs Lara decision** on where ownership belongs. Preserve the pure OTA decision functions and exercise the chosen ownership rules through the real loop scheduling order. See `am1-firmware.ino:254-280,417-428,525-563`, `FirmwareUpdateDecision.h:23-35`, `FirmwareTrialBoot.h:22-33`.

<a id="a2"></a>

**A2 · P1 · A durable snapshot and a usable contact list can disagree.** AppLink publishes the list and prepares an ACK after the snapshot write. The sketch then applies the list to contact slots. That step can fail to save, reject an ID unsuitable for a message header, or skip a new person because all 16 lifetime slots have been used. The capacity test shows this even with just one current contact. Only the console reports skipped slots. **needs Lara decision** on what “applied” promises and how archived slots count. Return contact-application results to the ACK and health paths according to that agreement. See `AppLink.h:249-266`, `am1-firmware.ino:430-436,529-534`, `ContactBook.h:96-124`, `tests/firmware/contact-storage-test.cpp:37-44`.

## 2. Clean architecture and shortcuts

**C1 · P2 · Every household gets US Central display time.** Startup installs a fixed Central timezone and daylight-saving rule. History converts an epoch through that rule, so elsewhere a message may show the wrong time or calendar day. Keep stored timestamps in UTC and make the display zone explicit. Adding an assignment or server setting for it **needs Lara decision**. See `am1-firmware.ino:480-482`, `ContactsUI.h:49-51`, `README.md:158`.

**C2 · P3 · The player retains a three-sample demo fallback.** Playback looks up one of three bundled names when a message path is empty. The current catalog requires a nonempty validated path and allows 16 sample/slot values. A future caller using the fallback could index past its table. Remove the demo path from production playback and report missing audio explicitly. See `SdPlayer.h:84-91`, `Manifest.h:14-19`, `Experience.h:38-43`, `Wav.h:10-14`.

## 3. Security

The Box requires port 443, a plausible clock and the ESP root bundle. The installed S3 configuration enables the full bundle and disables insecure ESP-TLS. The OTA parser bounds the manifest, verifies P-256 over the original bytes, rejects other targets and running-or-older sequences, checks each range and ETag, and finishes the signed image's SHA-256 before selecting a slot. These are controls worth preserving. See `DeviceTransport.h:19-30`, `FirmwareReleaseManifest.h:118-145`, `FirmwareSignature.h:48-62`, `FirmwareUpdateDecision.h:60-71`, `FirmwareHttpProtocol.h:115-134`, `FirmwareUpdater.h:108-136,171-181`.

<a id="s1"></a>

**S1 · P0 · Device and Wi-Fi credentials are recoverable from unprotected flash.** Preferences stores the operational bearer and pickup record as strings and the Wi-Fi password in a struct. The hardware-ID comparison detects a mismatched record but offers no secrecy for the bearer. The pinned stock S3 SDK disables NVS encryption, flash encryption and Secure Boot. Physical flash disclosure can expose reusable authority outside the Box. **needs Lara decision** on the production provisioning and service model. Protect secrets at rest and verify credential revocation and recovery on that production profile. See `AppCredentials.h:39-54,77-86,96-109`, `WiFiModel.h:13-29`, `WiFiSettings.h:45-52`, `README.md:74-89`. Installed `esp32s3-libs/3.3.12/sdkconfig:495-496,2982`.

<a id="s2"></a>

**S2 · P0 · A new assignment can inherit local conversations.** Pickup creates a fresh epoch for config snapshots. Contact files bind only to the hardware's public Box UUID, while history and drafts use the same card paths and numeric slots across pickups. Revocation deactivates recipients, yet Settings still exposes archived contacts and their history. On the same Box and card, a later household can see earlier recordings or recover an earlier draft for a contact both households know. **needs Lara decision** on retention, transfer and export at reassignment. Gate access to prior-assignment data until that decision is implemented. See `AppCredentials.h:39-42,100-107`, `AppLink.h:269-273`, `ContactBook.h:16-29,62-76,96-109`, `Storage.h:9-16,108-117`, `am1-firmware.ino:79-87`, `README.md:21-23,120-130`.

<a id="s3"></a>

**S3 · P0 · A bench USB console ships with pairing and destructive controls enabled.** Each newly issued, unexpired claim code is printed. Serial characters also enter the ordinary Record, Play and dial paths, including menu confirmation and SD export. A connected host or retained bench log can expose enrollment while a code is live, and the host can operate the Box without a physical button press. **needs Lara decision** on customer USB support privileges. Gate bench controls and live pairing output behind an explicit service mode while keeping ordinary diagnostic events free of secrets. See `AppLink.h:226-237`, `am1-firmware.ino:211-229,346-355,515-517`, `README.md:85-91,303-321`.

<a id="s4"></a>

**S4 · P1 · The production trust table cannot bootstrap the first field update.** Both slots are empty, and unknown key IDs are rejected before flash opens. That is a safe development default. Shipping one of these images would require a trusted physical update to install the first production public key. **needs Lara decision** on signer custody, rotation and recovery. Gate customer builds on the approved active and recovery keys, and exercise both acceptance and retirement with release artifacts. See `FirmwareSignature.h:15-25,52-62`, `FirmwareUpdater.h:122-135,184-187`, `tests/firmware/firmware-updater-test.cpp:252-256`, `README.md:79`.

**S5 · P1 · An older config can restore permissions locally.** A valid incoming snapshot is persisted and published without comparing its version to the current version for that assignment. A changed payload at the same version also replaces the saved copy. A stale server response can put a removed contact back on the dial before an ACK conflict is resolved. Actual server-side delivery admission was outside this review. **needs Lara decision** on version ordering, same-version changes and intentional config resets. Enforce the agreed rule before publication and on recovery. See `AppSnapshotStore.h:110-126`, `AppLink.h:249-266,296-298`, `am1-firmware.ino:231-242,430-436`.

**S6 · P1 · Failed-release suppression can forget a known-bad image.** The retry record remembers one hard-failed sequence. A later hard failure replaces it, and an invalid or unknown record decodes to a clean state. An older signed offer above the *running* sequence can therefore become eligible again. The native suite explicitly demonstrates loss of the block after record corruption. **needs Lara decision** on how long failed releases remain ineligible and how to recover an unreadable record. Preserve normal bootloader rollback while making reinstallation policy and degraded-state reporting explicit. See `FirmwareUpdateRecord.h:22-40,81-94`, `FirmwareTrialBoot.h:61-68`, `FirmwareUpdateDecision.h:60-68`, `tests/firmware/firmware-trial-runtime-test.cpp:239-250`.

## 4. Duplicate or overly complicated machinery

**D1 · P1 · The live history store carries the legacy UI and persistence layout.** The inherited legacy store and current store each reserve paired encoding buffers and full `Experience` objects. That type still contains 24 legacy messages and 16 drafts. Both ELFs allocate 30,296 bytes for the global storage object and a 4,576-byte frame for the metadata decoder on an 8,192-byte loop-task stack. The contact-only stack gate cannot catch growth here. **needs Lara decision** on the boundary between migration, durable metadata and UI state. Preserve old-card decoding and measure peak stack and static RAM before moving that boundary. See `LegacyStorage.h:5-14`, `Storage.h:7-18,55-64`, `Experience.h:38-48`, `Manifest.h:47-66`, `tests/firmware/check-contact-stack.py:18-30`.

**D2 · P2 · Three HTTP readers implement overlapping framing and retry rules.** App check-in rejects all transfer encodings. Messaging accepts chunked short receipts, and OTA has a separate streaming chunk decoder for manifests. Messaging recognizes HTTP-date Retry-After, app check-in accepts seconds, and OTA maps 429 to its local retry schedule. A proxy or server change can work on one route and stall another. **needs Lara decision** before moving module boundaries or changing accepted wire formats. Share bounded framing tests first, keeping route-specific body limits, range checks and receipt validation explicit. See `AppHTTP.h:48-92`, `MessageProtocol.h:41-55,122-130,161-205`, `FirmwareHttp.h:25-64,74-89`, `FirmwareHttpProtocol.h:83-89`.

## 5. Toolchain and libraries

**T1 · P2 · Several validated pins trail available releases.** Both boards built with the documented set. As of this review, Espressif has a 3.3.13 maintenance release and a 4.0.0 major release. GFX 2.0.1, ILI9341 1.7.1 and seesaw 1.8.0 postdate the pins. CLI 1.6.0 and BusIO 1.17.4 match the upstream releases checked. Qualify the core maintenance update and library changes on both boards, including I²S, display, TLS and rollback. Treat the major-core port as a separate compatibility exercise. See `README.md:55-70,199-202`, `BUILD.txt:1-3,108-114`. [Espressif 3.3.13](https://github.com/espressif/arduino-esp32/releases/tag/3.3.13), [4.0.0](https://github.com/espressif/arduino-esp32/releases/tag/4.0.0), [GFX](https://github.com/adafruit/Adafruit-GFX-Library/releases/tag/2.0.1), [ILI9341](https://github.com/adafruit/Adafruit_ILI9341/releases/tag/1.7.1), [seesaw](https://github.com/adafruit/Adafruit_Seesaw/releases/tag/1.8.0), [CLI](https://github.com/arduino/arduino-cli/releases/tag/v1.6.0), [BusIO](https://github.com/adafruit/Adafruit_BusIO/releases/tag/1.17.4).

**T2 · P2 · The native crypto suite depends on deprecated OpenSSL APIs and an Apple Silicon path.** It suppresses deprecation diagnostics for low-level SHA and EC calls. The runner hard-codes a Homebrew include/library prefix, making a clean Linux or Intel Mac run dependent on incidental system paths. Discover OpenSSL portably and migrate the host verifier to supported EVP interfaces while retaining the existing signature and streamed-digest vectors. See `tests/firmware/firmware-openssl.h:3-15,21-41`, `tests/firmware/run-cloud-s3-ux-tests.py:30-36`. [OpenSSL 3 migration guide](https://docs.openssl.org/3.0/man7/migration_guide/).

## 6. Robustness and scalability

<a id="r1"></a>

**R1 · P0 · A missing migration marker truncates committed history.** Startup branches on marker existence before checking current checkpoints. It opens the current catalog with truncating write semantics and recreates it from the retained legacy index. In a host check, removing only the marker changed one committed record and 80 catalog bytes to zero records and zero bytes on successful reopen. WAVs can survive while their index, contact associations and later draft metadata disappear. Inspect current checkpoints and catalog first. Permit fresh migration only after establishing that existing committed data is safe. See `Storage.h:90-113`, `LegacyStorage.h:40-53`, `README.md:144-149`, `tests/firmware/card-storage-test.cpp:14-19,35-37,50-53`. [ESP32 core file-open modes](https://github.com/espressif/arduino-esp32/blob/3.3.12/libraries/FS/src/FS.h#L29-L31).

<a id="r2"></a>

**R2 · P0 · Automatic NVS recovery can erase the Box's identity before setup.** The stock Arduino core erases the entire default NVS partition on either “no free pages” or “new version found” during initialization. Both layouts use the same 20 KiB partition for identity, credentials, Wi-Fi and OTA failure history. Next boot can generate a different UUID, breaking the saved link and access to the UUID-bound contact book. Keeping flash erase disabled during USB upload covers only the upload operation. **needs Lara decision** on recovery of an already assigned Box. Bench both NVS errors and establish how trusted identity and assignment are restored before choosing a provisioning or partition change. See `DeviceIdentity.h:29-43`, `AppCredentials.h:35-46`, `WiFiSettings.h:70-77`, `FirmwareUpdateStore.h:21-35`, `ContactBook.h:16-23`, `README.md:229-238`. [Pinned core initialization](https://github.com/espressif/arduino-esp32/blob/3.3.12/cores/esp32/esp32-hal-misc.c#L335-L346).

<a id="r3"></a>

**R3 · P0 · A trial timeout can reboot during a recording.** After the ten-minute trial window, audio/card activity buys one minute. At the end of that grace period rollback proceeds even while capture is active. Record remains available during grace, and the loop checks rollback before draining or finalizing the WAV. A late-started capture can be left as an unindexed partial file. **needs Lara decision** on the interaction once rollback is due. Preserve a bounded recovery deadline while giving a user who is allowed to start recording a safe finish. See `FirmwareTrialBoot.h:5-6,22-33`, `FirmwareTrialRuntime.h:28-40`, `am1-firmware.ino:146-155,159-181,491-497,521-523`, `tests/firmware/firmware-trial-boot-test.cpp:24-31`.

**R4 · P1 · A reset before the partition switch is recorded as a failed trial.** The durable trial marker is written before boot selection. If power fails between those operations, the old image boots. Reconciliation treats its different sequence as evidence the candidate ran and failed, then blocks that release. A healthy update might never reach that Box. Use boot-slot evidence to distinguish “selected and attempted” from “prepared only.” A change to the durable update state model **needs Lara decision**. See `FirmwareUpdater.h:171-181`, `FirmwareTrialBoot.h:72-90`, `am1-firmware.ino:394-409`, `tests/firmware/firmware-trial-runtime-test.cpp:178-194`.

**R5 · P1 · An interrupted OTA writer can stay open through an extended outage.** Suspend closes TLS but retains the flash writer and hash. With no network, service returns indefinitely. Retries saturate at one hour, with failed/downloading NVS writes on interrupted/resumed attempts. Meanwhile recording must allocate a contiguous 16–32 KiB queue, DMA buffers and a 6 KiB task stack. This makes memory available to the microphone depend on earlier OTA activity, especially on the no-PSRAM board. Bound the lifetime of a suspended writer, avoid redundant persistence, and measure the largest internal block through OTA interruption followed by recording on both boards. See `FirmwareUpdater.h:54-76,198-225`, `FirmwareUpdateDecision.h:47-52`, `FirmwareUpdateStore.h:28-38,89-99`, `MicRecorder.h:101-126`, `tests/firmware/firmware-updater-test.cpp:345-373`.

**R6 · P2 · New arrivals and cold boot still scan lifetime history.** Every newly received WAV goes through a path lookup. Looking up one absent path after 2,002 committed messages opened the catalog exactly 2,002 times in the SD mock. Deleted slots remain in that scan. Startup and clear-history also walk the full catalog on the foreground task. A long-lived Box can spend progressively longer saving its next message or reaching the UI. Extend the cached-browsing performance checks to first delivery, restart and deletion, then bound the SD work done in one loop pass. See `MessageReceiver.h:119-137`, `Storage.h:19-24,45-52,157-165,196-209`, `tests/firmware/history-performance-test.cpp:10-32`.

**R7 · P2 · Unreferenced audio has no reclaim path on the Box.** Capture abort closes a partial file, and a successful replacement records the new draft without reclaiming the previous WAV. History deletion visits catalog entries and skips files already tombstoned, including after an interrupted unlink. Repeated short recordings, retakes or incomplete cleanup can leave a card full of audio the menus cannot manage. **needs Lara decision** on retention for recoverable drafts and partial audio. Make reclamation restartable and verify every candidate against live drafts and history before removal. See `StreamingWav.h:37-44,69-77`, `am1-firmware.ino:141-157,171-175`, `LegacyStorage.h:115-121`, `Storage.h:196-207`.

**R8 · P2 · The loop can wait forever for an audio worker or USB read.** Microphone shutdown polls for worker completion without a deadline. USB unmount waits indefinitely for a mutex covering the physical SD read. If either dependency wedges, input and trial evaluation stop. The pinned Arduino core starts with the loop-task watchdog disabled. Add a bounded, observable failure path that preserves ownership of any in-flight buffer or card operation, and verify it with a stalled worker/read. See `MicRecorder.h:40-47,93-100`, `USBDrive.h:20-25,49-53`, `am1-firmware.ino:196-209,491-495`. [Pinned Arduino loop watchdog](https://github.com/espressif/arduino-esp32/blob/3.3.12/cores/esp32/main.cpp#L109-L116).

## 7. Test gaps, documentation and reproducibility

<a id="q1"></a>

**Q1 · P1 · A rejected app exchange can pass the OTA self-test.** The trial observer sees a completed health or snapshot 2xx before the handler validates the result and applies the snapshot. A health 201 is terminal for AppLink and successful for the trial in an existing test. A complete HTTP 200 with unusable snapshot data can also confirm the image. **needs Lara decision** on what constitutes a working Box during a trial. Drive confirmation from the agreed operational outcome and test it through AppLink and the trial runtime together. See `AppLink.h:35-42,60-66,249-266,315-321`, `FirmwareTrialRuntime.h:17-25,78-89`, `tests/firmware/app-link-test.cpp:595-601`.

<a id="q2"></a>

**Q2 · P1 · Artifact checks do not bind a binary to the release being signed.** Default builds reuse sequence 1. The size gate gets its target from an argument, and manifest parsing maintains another copy of the target/slot table. The 8 MB build passed the 4 MB size check, as did an empty file. The signed digest would faithfully authenticate whichever bytes the publisher chose. **needs Lara decision** on the device/publisher release identity contract. Before signing, validate a real app image and bind target, embedded release stamp, partition layout and digest to one build record. See `FirmwareRelease.h:5-26,33-49`, `FirmwareReleaseManifest.h:44-56,134-145`, `tools/check-firmware-size.py:9-31`, `README.md:220-227`.

**Q3 · P1 · Host success stops at the production TLS, crypto and flash adapters.** The app transport mock asserts a bundle callback exists and immediately connects. The signature suite substitutes OpenSSL, and installer tests select a fake partition. A regression in hostname verification, the mbedTLS build, Arduino Update, bootloader state or rollback-hook linkage can escape all 26 suites. Keep host fault injection and record a two-board release qualification with real certificate rejection, signed installation, power cuts around selection, offline retries and return to the prior slot. See `tests/firmware/app-support/esp_tls.h:21-29`, `tests/firmware/firmware-openssl.h:21-35`, `tests/firmware/firmware-updater-test.cpp:66-93`, `FirmwareCryptoMbedTls.cpp:6-35`, `FirmwareInstaller.h:14-23`, `FirmwareRollback.cpp:1-4`.

**Q4 · P2 · Release evidence can drift from the source revision.** The leading build record describes F1 with 20 suites. The current runner has 26, and today's flash and static RAM numbers differ. Board compilation, size checks and ELF checks are separate manual commands. A green native run gives the next maintainer no indication which target artifacts were checked. Record the commit, resolved versions, FQBN and gate results together for both target builds, keeping historical measurements clearly dated. See `BUILD.txt:1-26`, `README.md:199-224,325-333`, `tests/firmware/run-cloud-s3-ux-tests.py:13-20`, `tests/firmware/check-contact-stack.py:18-30`.

## Checks on this revision

| Built with CLI 1.6.0, core 3.3.12 and README library pins | App image | Slot / usage | Bytes left to 85% gate | Static RAM | Contact frames, boot / sync / save |
| --- | ---: | ---: | ---: | ---: | --- |
| 4 MB / 2 MB PSRAM | 1,479,504 B | 1,966,080 B / 75.25% | 191,664 | 183,500 B | 240 / 304 / 176 B |
| 8 MB / no PSRAM | 1,476,656 B | 3,342,336 B / 44.18% | 1,364,329 | 183,408 B | 240 / 304 / 176 B |

All 26 native suites passed with UBSan configured to halt on the first error. All four size-tool unit tests passed. Both generated partition tables contained two equal app slots and a 20 KiB NVS partition at 0x9000. Both ELFs contained the application's strong `verifyRollbackLater` symbol. The README's example release stamp also compiled on the 4 MB target. Static RAM and stack-frame sizes are compiler measurements. Runtime heap and stack minima require the bench.

## What I could not check

No Box, USB upload, physical card or production assignment was used. Physical brownouts, flash/eFuse provisioning state, USB host behavior, watchdog recovery, Wi-Fi/TLS reconnect timing, microphone DMA under SD stalls and actual rollback on either Feather remain unverified. Live Vercel admission, snapshot ordering, claim/revocation, publisher key custody and cross-Box delivery also remain unverified. The empty production trust table prevents an end-to-end signed update with this exact build.

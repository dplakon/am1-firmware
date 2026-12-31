# AM-1 firmware

AM-1 is a small voice-message box for family communication. Turn the dial to choose a contact, hold Record to speak, preview the draft, and click the dial to send it. Messages travel through the AM-1 device server over authenticated HTTPS and are saved on the device’s SD card for playback.

This repository contains the **ESP32-S3 Feather + 2.4-inch TFT FeatherWing firmware**, currently revision 6. The same sketch runs on every Box. Each Box links to the AM-1 app and uses its operational credential for both check-in and messaging.

## Device features

- Real microphone recording and speaker playback: mono, 32 kHz, 16-bit PCM WAV, up to 60 seconds per recording.
- Recording EQ reduces 375 Hz by 6 dB and boosts 3 kHz by 6 dB. A soft-knee 2:1 compressor follows the EQ, with a threshold near −18 dBFS, 12 ms attack, 120 ms release and 4 dB of fixed makeup gain.
- Message playback uses gentler EQ (−3 dB at 375 Hz, +3 dB at 3 kHz), soft-knee 1.5:1 compression at the same threshold and timing, and 1 dB of fixed makeup gain before the volume control. The effect runs during playback and supports both 32 kHz and legacy 8 kHz WAVs.
- Draft preview, retry and send. Failed sends keep the draft; very short or failed recordings preserve the previous draft.
- One contact or history item per screen, smooth antialiased monospaced text, and status messages limited to 20 characters on one header line.
- When asleep with no unread messages, a blue ring, red ball and white triangular pyramid gently animate, matching the dial, record and play controls in the marketing film's style. New messages restore the large unread count; the dial wakes the box as before.
- Message history with send/receipt dates, heard/unheard counts, individual deletion and clear history.
- Play starts with the selected contact’s oldest unheard message and continues through the newest unheard message.
- On-device Wi-Fi selection and password entry, saved credentials, reconnect, and volume control.
- Soft dial ticks and distinct short bleeps for dial click, Record and Play; generated locally and controlled by the volume setting.
- SD-capacity-based history with bounded RAM use; no fixed 24-message limit.
- Read-only USB access to the SD card for copying recordings to a computer.
- Sleep screen with an unread count, notification bleeps on arrival and periodic reminders while idle. Volume zero mutes notifications.
- Direct recipients and their names come from the linked Box’s Allowlist. Group destinations sync separately. Archived conversations are available under Settings → Contacts.
- Verified HTTPS, durable SD saves before delivery ACKs, and replay detection after an interrupted transfer or reboot.

A send confirmation means the server queued the recording. The receiving Box normally checks for messages every 30 seconds while idle.

## Hardware

Supported boards are **Adafruit Feather ESP32-S3, 8 MB flash / no PSRAM** and **Adafruit Feather ESP32-S3, 4 MB flash / 2 MB PSRAM**, with **Adafruit 2.4-inch TFT FeatherWing v2 (#3315)** stacked onto it. Other parts are an SPH0645 I²S microphone, MAX98357A I²S amplifier and speaker, a seesaw rotary encoder, Record/Play buttons, and a FAT16/FAT32 SD card in the FeatherWing slot.

[`BoardConfig.h`](BoardConfig.h) is the source of truth for wiring and audio settings. The current pin map is:

| Connection | S3 GPIO / configuration |
| --- | --- |
| TFT chip select / data-command | 9 / 10; reset shared with board |
| SD chip select | 5 |
| Shared SPI clock / MOSI / MISO | 36 / 35 / 37 |
| Touch IRQ | 6 reserved; touch is not used by the UX |
| Microphone + amplifier bit clock | A0 / GPIO 18 |
| Microphone + amplifier word select | A1 / GPIO 17 |
| Amplifier data input | A5 / GPIO 8 |
| Microphone data output | A2 / GPIO 16; microphone SEL to GND |
| Play button | TX / GPIO 39; other contact to GND |
| Record button | RX / GPIO 38; other contact to GND |
| Encoder SDA / SCL | 3 / 4 over STEMMA QT |
| QT power enable | GPIO 7, driven high |
| Encoder address / switch | `0x37` with A0 address bridge / seesaw pin 24 |

The display is landscape at 320×240 with rotation `3`. Buttons use internal pull-ups. Use the Feather’s USB connection with a data-capable cable for uploads, Serial Monitor and USB file access.

## Set up and upload

### Arduino IDE

1. Clone or open this repository in a folder named **`am1-firmware`**, matching `am1-firmware.ino`.
2. Install **esp32 by Espressif Systems 3.3.12** through Boards Manager.
3. Install the libraries below through Library Manager.
4. No private configuration header is needed. Each box creates its own identity during first-run setup.
5. Open [`am1-firmware.ino`](am1-firmware.ino), select the board and port, then use the stamped CLI build and upload instructions below.

Validated library versions:

| Library | Version |
| --- | --- |
| Adafruit GFX Library | 2.0.0 |
| Adafruit ILI9341 | 1.7.0 |
| Adafruit seesaw Library | 1.7.9 |
| Adafruit BusIO | 1.17.4 |

SPI, Wire, SD, Preferences, Wi-Fi and USB support come with the ESP32 core.

Select the board and partition scheme to match the physical Feather:

| Hardware | Tools > Board | Partition Scheme | Bytes per app slot | PSRAM |
| --- | --- | --- | ---: | --- |
| 8 MB flash / no PSRAM | Adafruit Feather ESP32-S3 No PSRAM | Default (3MB APP/1.5MB SPIFFS) | 3,342,336 | Not applicable |
| 4 MB flash / 2 MB PSRAM | Adafruit Feather ESP32-S3 2MB PSRAM | Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS) | 1,966,080 | QSPI PSRAM |

Both layouts use the stock ESP32 bootloader and two application slots (`app0` and `app1`). A linked, idle Box checks for signed Wi-Fi firmware updates 1–3 minutes after boot, then every 6 hours ± 30 minutes. The active and backup public keys are registered in `FirmwareSignature.h`. Verify a signed update on a test Box before relying on remote recovery. Both Feathers use the same wiring and store recordings on the SD card.

A pending trial accepts a valid combined check-in (200), a legacy health response (204) or a successfully handled snapshot. The scheduled authenticated manifest check can also confirm the trial when the server returns no offer (204) or a valid signed offer (200). During the trial this check never starts another installation. An unexpected 2xx, invalid offer or failed snapshot save cannot confirm the image. If still unconfirmed at ten minutes, the Box blocks new recordings. A recording already underway gets up to one additional minute before the loop finishes it through the normal draft save path, then allows rollback.

Shared board settings:

| Setting | Value |
| --- | --- |
| USB Mode | USB-OTG (TinyUSB) |
| USB CDC On Boot | Enabled |
| USB Firmware MSC On Boot | Disabled |
| Upload mode | USB-OTG CDC (TinyUSB) |
| Other settings | Board defaults; do not erase all flash for normal upgrades |

The firmware implements its own SD export interface. **USB Firmware MSC On Boot** exposes a different firmware-update interface and must remain disabled.

### First shipment

Use the [family pilot checklist](docs/family-pilot.md) before flashing. The five family units use the existing plaintext NVS layout. The Wi-Fi password and device credentials remain readable in a flash dump. Signed Wi-Fi updates remain enabled. No eFuse provisioning is required. Do not install on units with encrypted storage.

### Staying connected

A linked Box offers **Find network?** when it has no saved Wi-Fi or stays offline for two minutes. Click the dial to scan, turn it to dismiss, or press Play for local audio. Automatic retries continue behind the prompt. After dismissal, use Settings → Wi-Fi to try again.

**Checking app link** means sending is paused. Local history stays available while the Box retries. A successful authenticated check-in clears the warning. Three or more complete unauthenticated replies spanning at least 30 minutes confirm revocation. An explicit `box_not_linked` response still unlinks immediately.

### Link a new Box

On an unlinked Box, join Wi-Fi, open **Settings → AM-1 app**, and enter the displayed link code in the app. After pickup, the Box uses its operational credential to fetch its config snapshot and to exchange recordings. Manage the Allowlist in the app.

A new Box generates a public UUID. After linking, it binds the installed card to that UUID and the current pairing in `/am1-owner.bin`. An update reopens a matching archive in place. For cards from the preceding firmware, the Box checks both saved configuration snapshots against the Box UUID and pairing ID in NVS before writing the ownership marker. Both copies must agree and pass their integrity checks. This identifies the archive by its saved configuration. Older WAV files have no individual ownership tags.

If no snapshot files or snapshot marker exist, a linked Box adopts an unbound card unless it finds conflicting ownership evidence. This includes older /am1-net and /am1-v2 folders. Keep cards with their original Box because an unmarked card cannot prove its origin. Older folders remain available over USB. If snapshot evidence is incomplete, damaged or belongs to a different assignment, the archive stays closed to playback and USB export. A recognized revocation also locks it. The recordings on the physical card remain unencrypted.

To start over with the card installed, open **Settings > Disk > Erase & set up again**. Play cancels. Holding the physical Record button for three seconds confirms erasure of **all files on the card**, the saved Wi-Fi network and the local pairing. Keep the Box powered. Cards that decline the hardware erase command are overwritten sector by sector and can take substantially longer. After a successful erase the Box formats the card, restarts with a new public UUID and can be linked again. An interruption during card erasure requires fresh confirmation at startup. If only setup cleanup remains, startup finishes it. The installed firmware and OTA retry history survive a reset. Remove the old registration from the app separately.

## Using the box

| Screen | Turn dial | Click dial | Record | Play |
| --- | --- | --- | --- | --- |
| Contact | Choose contact or Settings | Open history | Hold to record; release to finish | Play unheard messages oldest first. If all are heard, replay the latest received message. |
| Draft | Dial away to discard a direct draft. Group drafts stay available. | Send | Hold to replace draft | Preview / pause |
| Sending | Locked | Locked | Cancel send, keep draft | Locked |
| History | Choose message | Open delete confirmation | Back to contacts | Play / pause selected message |
| Settings | Choose Volume, Wi-Fi, Disk, Contacts, AM-1 app, available group options or Back | Open selection | Back | — |
| Volume | Adjust in 5% steps | Done | Back | — |
| Confirmation | Choose item using the caret | Confirm selection | Cancel | — |
| USB drive | — | Done after ejecting on computer | — | — |

To discard an unsent direct message, turn the dial to another contact, a group, or Settings. The recording stays on the SD card, but returning to the contact will no longer offer it for sending.

New recordings trim 25 ms from the start after mic warm-up and 75 ms from the end to remove Record-button noise. A 10 ms fade smooths each new edge. A recording with less than 0.5 seconds of audio after trimming is discarded. Recording stops automatically when it has enough audio for a 60-second WAV. Browsing, recording or opening history stops the contact autoplay sequence. Delete confirmations initially select Cancel. Clear history preserves unsent drafts.

Turning the dial produces a soft 16 ms damped tap. Clicking the dial, pressing Record and pressing Play produce distinct 40 ms bleeps with soft edges and an 8 ms quiet tail. Hold Record until the ready bleep (or the recording screen when muted) before speaking. The Box prepares the WAV before that cue, so a slow card can delay the bleep without overflowing the microphone buffer. Button actions wait for their cue through the main loop, then release the shared I²S interface before recording or playback begins. Releasing Record during its cue still finishes the attempted recording; short attempts preserve the previous draft. New input completes a waiting action before routing the next input. Feedback is muted at volume zero and during microphone capture and USB export. Dial ticks are skipped while message playback or message transfers remain active. No sound files are needed on the card.

### Wi-Fi

Open **Settings → Wi-Fi → Find network**. Turn to select a network and click the dial. For password entry, turn through characters and Space/Delete/Back, click to add, press Record to switch character banks, and press Play to join. The screen shows the typed password; beyond 24 characters, it shows a leading ellipsis and the last 21 characters so new input remains visible. Wi-Fi settings also offer disconnect/reconnect and forget-network actions.

### Copy recordings over USB

1. Connect the box to the computer with a USB data cable.
2. Choose **Settings → Disk → Mount USB** on the box.
3. Open the SD volume in Finder or the computer’s file manager. Its name comes from the card’s existing volume label.
4. Copy `.wav` files from `am1-box`: `rec-*.wav` are local recordings and `m-*.wav` are incoming recordings.
5. Wait for copying to finish, **eject the SD volume on the computer**, then click **Done** on the box.

The card is advertised as write-protected, and USB write requests are rejected. This exposes the existing SD filesystem, including app metadata; it does not format or rename the card. The computer may see an empty removable-drive interface outside export mode.

During export, audio, message transfers, notifications, sleep, SD writes and display refresh are paused. The TFT and SD share SPI, so the screen stays static to prevent bus collisions. Eject disables further reads; the app remains paused until Done. Exit waits for any in-flight read before resuming app or display access. Clicking Done during a copy can interrupt that copy, so eject first. When battery-powered, disconnecting the cable also leaves the box paused until Done.

USB export requires a linked Box with a verified archive and working storage. Use a separate reader for damaged cards. See the [USB screen preview](docs/usb-drive-preview.png).

## Storage and recovery

History uses an append-only catalog on the card, with four cached records and a frozen display snapshot in RAM. Latest-message and history-tail positions are indexed per contact during startup; repeated empty-contact lookups do not scan archived history. History browsing reuses its last position, and sleep snapshots and idle audio service do not look up messages on the card. It does not allocate a larger array as history grows or require PSRAM. Disk settings shows message count and actual free filesystem space in MiB, labelled MB. Startup scans the catalog and sequential browsing reuses its position; very large histories take longer to scan or clear.

Admission checks use actual free space, a **64 KiB safety reserve**, and metadata allowance. Starting a recording requires room for the full 60-second WAV, about 3.84 MB; receiving checks the incoming WAV’s actual size. When space runs out, existing audio remains available, drafts are retained, and incoming messages remain queued on the device server. Deleting audio frees space for later messages.

Files under `/am1-box/`:

| File | Purpose |
| --- | --- |
| `history.bin` | Immutable 80-byte direct messages in arrival/send order |
| `group-history.bin` | Immutable 256-byte group messages by stable group slot, with inline dates and sender labels |
| `group-card0.bin`, `group-card1.bin` | Verified group catalog length and generation |
| `group-store.ready` | Presence marks completed group import |
| `<group UUID>/<n>.msg` | Original GM01 records retained after import |
| `<group UUID>/<membership UUID>.0`, `.1` | Alternating group draft descriptors |
| `g-*.wav`, `*.wav.gone` | Incoming group audio and group deletion receipts |
| `card0.bin`, `card1.bin` | Verified checkpoints for committed catalog length, volume and draft state |
| `card-store.ready` | Published only after migration completes |
| `users0.bin`, `users1.bin`, `users.ready` | Verified user IDs and display names for stable on-card conversation slots |
| `state0.bin`, `state1.bin` | Retained legacy index files; no longer updated after migration |
| `rec-*.wav`, `m-*.wav` | Local and received audio |
| `*.wav.date` | Checksummed send/receipt date; unavailable dates are not invented |
| `*.wav.heard` | Durable heard receipt |
| `*.wav.deleted` | Durable deletion receipt, also preventing duplicate re-download |

Initial migration builds `history.tmp` before publishing the catalog. When the marker is missing, the Box validates existing checkpoints and scans committed records before restoring it. A catalog with no valid checkpoint requires manual recovery. Back up the entire card before repair.

On the first group boot, the Box reads numbered GM01 files in numeric order within each saved group, including archives. It logs and skips unreadable or damaged files. It verifies records in `group-history.tmp` and both group checkpoints before renaming the catalog and creating `group-store.ready`. A power cut before publication leaves the original files available to retry. **Keep the marker with the catalog.** Removing it requests a fresh import. Older firmware sees the original files only. New group messages have no `.msg` copy, and after publication the Box does not import files added by a downgrade.

Both catalogs ignore uncommitted partial tails and overwrite them on retry. Receive acknowledgements follow verified storage commits. A checkpoint write failure blocks further appends to that catalog until restart. Serial reports the first damaged record in each catalog. A short or inaccessible catalog or two invalid checkpoints stop the affected store. An interrupted group delivery can reuse an existing WAV only when its bytes match the verified download.

Direct deletion verifies a receipt before removing audio. Group deletion retains the WAV and hides the row with a `.gone` receipt. Clear history operates message by message: an interrupted clear leaves completed deletions intact and remaining messages available for a retry. Small catalog entries and receipts remain after deleting audio and still consume real SD space. Natural filesystem/file-size and identifier limits apply.

Date labels show local queue acceptance time for sent messages and local receipt time for incoming messages, not the sender’s original recording time. Old messages or messages without a reliable clock/date record show **Date unavailable**.

## Development

### Repository map

| File / directory | Responsibility |
| --- | --- |
| `am1-firmware.ino` | Hardware startup, input routing, audio/network scheduling, USB mode and screen snapshots |
| `BoardConfig.h` | Hardware constants |
| `AppEndpoint.h`, `AppHTTP.h` | App hostname and bounded incremental HTTPS exchanges over the shared TLS slot |
| `AppProtocol.h`, `AppJson.h` | Device request bodies, response validation, storage bands and bounded JSON reader |
| `AppAllowlist.h` | Bounded snapshot allowlist parser and Box UUID lookup |
| `AppCredentials.h`, `AppSnapshotStore.h` | Hardware-bound app credentials in NVS and verified config snapshots on SD |
| `AppLink.h`, `AppLinkUI.h` | Enrollment, check-in scheduling and the band-rendered AM-1 app screen |
| `DeviceIdentity.h` | Hardware-bound, persistent public Box UUID |
| `FirmwareRelease.h` | Board-specific release target and slot size, release version and sequence, and boot log format |
| `Experience.h` | Thread selection, dial order, unread counts, draft/history navigation and playback sequencing |
| `ContactsUI.h`, `WiFiUI.h`, `ScreenStyle.h` | Screens, typography, controls and short status headers |
| `SmoothFont.h`, `SmoothFontData.h`, `tools/fonts/` | Native-size antialiased font renderer, flash atlas, source font, license and generator |
| `GroupBook.h`, `GroupProtocol.h`, `GroupService.h` | Group snapshots, offline mute, streaming delivery, confirmation and ACK |
| `GroupHistory.h` | Group recordings, playback eligibility and mute updates |
| `ContactBook.h`, `ContactSettingsUI.h` | Stable Allowlist slots and the shared Contacts and Groups list |
| `IdleShapes.h` | Procedurally shaded campaign shapes for the empty sleep screen; no image assets or extra framebuffer |
| `DisplayCanvas.h` | Eight-row RGB565 rendering buffer, 5,120 bytes |
| `Catalog.h` | Shared append, checkpoint, record cache and receipt operations |
| `Storage.h`, `GroupCatalog.h` | Direct and group formats, boot recovery and import |
| `LegacyStorage.h`, `Manifest.h` | Legacy index reader/import support and metadata encoding |
| `MicRecorder.h`, `MicFilter.h`, `StreamingWav.h` | I²S microphone capture, filtering and durable WAV output |
| `SdPlayer.h`, `Wav.h` | WAV parsing and I²S speaker playback |
| `MessageUploader.h`, `MessageReceiver.h`, `MessageProtocol.h`, `DeviceTransport.h` | Incremental authenticated HTTPS transfers and receive acknowledgement |
| `WiFiModel.h`, `WiFiSettings.h`, `DeviceIdentity.h` | Network setup, saved credentials and persistent device identity |
| `MessageAlert.h`, `ControlSound.h`, `NotificationSound.h` | Unread-message reminders, control feedback and shared generated-audio output |
| `USBDrive.h`, `ReadOnlyBlocks.h` | Read-only mass-storage callbacks and bounded raw-sector reads |
| `tests/firmware/` | Native C++ regression tests and hardware/filesystem mocks |
| `BUILD.txt` | Last recorded board build size and validation results |

Normal audio, SD and display work runs through the main loop. A microphone worker drains I²S into a PCM queue without accessing the filesystem. At recording start the firmware budgets for the queue, DMA buffers and task stack together. It tries smaller queue and DMA pairs when RAM is tight (32/24, 24/16 or 16/12 KiB). Smaller buffers tolerate shorter stalls but preserve the same sample rate and recording length. The queue retains the final 75 ms for trimming, and the WAV writer holds just the 10 ms fade. USB callbacks access SD only in the dedicated export mode. Screen snapshots prevent incoming state changes from tearing the band-rendered UI.

### Build and upload with Arduino CLI

These commands assume `arduino-cli` is on your PATH and you are in the repository root. Configure its sketchbook/library directory to match Arduino IDE if you use both tools.

```sh
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.12
arduino-cli lib install "Adafruit GFX Library@2.0.0" "Adafruit ILI9341@1.7.0" "Adafruit seesaw Library@1.7.9" "Adafruit BusIO@1.17.4"
```

Choose the settings for the physical Feather.

**4 MB flash / 2 MB PSRAM**

```sh
fqbn=esp32:esp32:adafruit_feather_esp32s3:PartitionScheme=min_spiffs,PSRAM=enabled
target=adafruit_feather_esp32s3_4mb_psram
```

**8 MB flash / no PSRAM**

```sh
fqbn=esp32:esp32:adafruit_feather_esp32s3_nopsram:PartitionScheme=default_8MB
target=adafruit_feather_esp32s3_8mb_nopsram
```

Compile and check the application image against the 85% slot limit.

```sh
arduino-cli compile --build-property 'compiler.c.elf.extra_flags=-Wl,--wrap=nvs_flash_init' \
  --build-property 'compiler.cpp.extra_flags=-DAM1_FIRMWARE_RELEASE_SEQUENCE=4 -DAM1_FIRMWARE_RELEASE_VERSION="r8"' --fqbn "$fqbn" --build-path "build/$target" .
python3 tools/check-firmware-size.py "build/$target/am1-firmware.ino.bin" "$target" --sequence 4 --version r8
```

The linker option routes core initialization through `NvsStartup.h`. Boot stops on initialization errors without automatically formatting NVS.

Both release flags are required. Replace the pilot example in both commands for future releases. Use a decimal sequence from 1 through 2147483647 above previous releases and a quoted version of 1–32 characters from `[0-9A-Za-z._-]`. The size check verifies one matching image stamp and the family profile.

With one matching Feather attached, preflight the image, partition layout and port. Substitute `8mb` for the no-PSRAM Feather. After checking the output, repeat with `--upload`. Leave flash erase disabled.

```sh
python3 tools/flash-test-box.py "build/$target" --board 4mb --sequence 4 --version r8
```

### One-time USB move to the OTA layout

For a Box running a TinyUF2 layout, note its public Box UUID from the serial console before uploading. Compile and pass the size check above for that Feather. Keep **Erase All Flash Before Sketch Upload** disabled. Never erase flash for this move.

```sh
arduino-cli board list
arduino-cli upload --fqbn "$fqbn" --port /dev/cu.YOUR_DEVICE --input-dir "build/$target" .
```

Use the Box’s actual USB port. Arduino CLI writes the stock bootloader at `0x0`, the partition table at `0x8000`, `boot_app0` at `0xe000`, and the application at `0x10000`. The upload leaves the SD card untouched. NVS stays at `0x9000` with a length of 20 KiB, preserving the Box identity, link credential and Wi-Fi settings. After upload, open Serial Monitor at 115200 baud. Check the `[BOOT] firmware` line for the selected target and `partition=app0`, then confirm `[BOOT] ready` and the same Box UUID.

### Firmware safety

[Safety gates and recovery guide](docs/firmware-safety-gates.md) covers the two CI builds, OTA and static DRAM limits, source lint and the expected OTA memory shortfall at maximum group capacity. Every PR and push to main runs these checks. CI uses an r14 sequence 11 test build stamp and never publishes or flashes an image.

### Run native tests

The suite requires Python 3, `clang++` with C++17 and UndefinedBehaviorSanitizer support, and the installed Adafruit GFX source. On macOS, the compiler comes with Xcode Command Line Tools. The suite uses a simulated SD card and a scripted TLS connection.

```sh
python3 tests/firmware/run-cloud-s3-ux-tests.py \
  --libraries "$HOME/Maker/libraries"
```

Change `--libraries` to your Arduino sketchbook’s `libraries` directory. It defaults to `~/Maker/libraries` and supports both root-level and `src/` GFX layouts. Tests build into temporary directories and do not modify a real SD card.

The runner discovers all native suites and uses frozen synthetic responses for both wire tests. To check direct and group messaging across repositories, generate the examples from the `am1` app repository root with its test dependencies installed.

```sh
AM1_WIRE_CAPTURE_DIR=/tmp/am1-wire npm test -- tests/box-messages/firmware-wire.test.ts tests/box-messages/group-wire.test.ts
```

Then run the native suite from the firmware repository root.

```sh
python3 tests/firmware/run-cloud-s3-ux-tests.py --wire-examples /tmp/am1-wire
```

The direct test reads both server-generated config snapshots and feeds the binary HTTP responses through the Box uploader and receiver. It checks the WAV and contact on the simulated card, restarts the receiver before ACK, replays the delivery and verifies one history entry and the ACK request.

The group wire test uses server-generated Sibs snapshots, upload receipt, poll and confirmation. It checks the outgoing address, replays a delivery across reboot, rejects a corrupt WAV and a stale confirmation, checks Jeanne’s label and retries an offline mute. The scripted transport checks the ACK request. No hardware or live credentials are involved.

The native suites cover UX/playback, display-band parity, persistent state/identity, deletion/recovery, dates, USB block boundaries, USB lifecycle/read-only behavior, SD-backed history, and one-minute streaming WAV limits. Storage coverage includes 2,026 messages, migration retry, browsing both ways, restart, free-space rejection, partial writes, heard-save failures, duplicate delivery, interrupted clear, frozen frames, damaged record isolation and truncated catalog rejection.

`tests/firmware/app-link-test.cpp` drives the app client through a scripted ESP-TLS adapter and the in-memory NVS and SD mocks. It covers the UI frame, credential rotation and read-back, torn/corrupt snapshots, ACK replay after reboot, health fields, storage bands, request pacing and credential isolation. It opens no sockets.

The display suite also checks the empty sleep animation at several poses, its 12-second loop, band clipping, and absence on awake/unread screens. [Animated preview](docs/idle-shapes-preview.gif) comes from the actual C++ renderer at the existing 150 ms display cadence. Animation uses the frozen frame timestamp and the existing eight-row buffer; each band calculates only its visible shaded pixels. It does not access SD, allocate memory or change audio/network scheduling. Physical frame timing still needs checking on a box.

### Signed firmware verification

The native signature suite links OpenSSL 3 (`/opt/homebrew/opt/openssl@3` on Apple Silicon). Its TEST ONLY fixture signs the seven lines in `tests/firmware/fixtures/TEST-ONLY-firmware-release/manifest.txt`, including the final LF. The matching 8,193-byte image has byte `i % 251` at offset `i`. The Box uses the ESP32 core's mbedTLS. The production key table excludes the fixture key.

For the F6 bench measurement, use the fixture bytes and inject its public point as `testKeys` for one verification on an idle Box. Capture both internal-heap readings before printing. The two measurements show how much free memory and contiguous space remain after the verifier releases its mbedTLS contexts.

```cpp
const auto freeBefore = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
const auto largestBefore = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
const auto result = am1firmware::verifyFirmwareReleaseSignature(manifestBytes, manifestLength, signatureHex, testKeys);
const auto freeAfter = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
const auto largestAfter = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
const auto* status = std::get_if<am1firmware::FirmwareSignatureStatus>(&result);
Serial.printf("[AM1FW bench] verified=%d free_before=%u largest_before=%u free_after=%u largest_after=%u\n",
              status && *status == am1firmware::FirmwareSignatureStatus::Verified,
              unsigned(freeBefore), unsigned(largestBefore), unsigned(freeAfter), unsigned(largestAfter));
```

### Smooth typography

[Screen preview](docs/smooth-type-preview.png) shows the actual firmware renderer. AM1 UI uses native-size outlines with 16 coverage levels per pixel, replacing the enlarged 5×7 bitmap font. Fixed advances, line spacing, wrapping and the 20-character status limit remain the same. Header, contact/history, Wi-Fi, settings, sleep, startup and error text share the renderer. Text on the yellow unread badge blends against yellow rather than black.

The four ASCII atlases occupy 100,035 bytes of flash. No SD font files or extra framebuffer are needed; a 32-byte temporary blend palette and 16 bytes of persistent clipping state are the only added rendering storage. Drawing skips rows outside the current eight-row band. Tests check every printable ASCII glyph at every size, antialiased edges on both backgrounds, bounds, and band/full-frame equality. Refresh timing still needs physical verification.

The source font is [IBM Plex Mono Medium](https://github.com/google/fonts/tree/main/ofl/ibmplexmono), copyright 2017 IBM Corp., distributed with its [SIL Open Font License](tools/fonts/OFL.txt). The derived atlas is named AM1 UI and remains under that license. The original TTF is included so normal builds and regeneration do not require downloading a font. Source SHA-256: `a9b4c49bb299e05b5f6c481e7fb5e78943d2793249a0c8874ab574a2d1ea6755`.

Only font regeneration requires FreeType development headers/libraries. With Homebrew FreeType on Apple Silicon, run from the repository root:

```sh
clang++ -std=c++17 -I /opt/homebrew/include/freetype2 \
  tools/fonts/bake-font.cpp -L /opt/homebrew/lib -lfreetype -o /tmp/am1-bake-font
/tmp/am1-bake-font tools/fonts/IBMPlexMono-Medium.ttf SmoothFontData.h
```

The generator fits all printable glyphs, including descenders and punctuation, into the existing cells and rejects clipping. Regenerate previews and run the display suite after changing the atlas. Regular Arduino builds use the checked-in header and do not need FreeType.

For UI edits, keep important text readable at 320×240, status phrases at **20 characters or fewer**, and rendering independent of filesystem access during USB export. For storage or transport edits, preserve the rule that incoming messages are acknowledged only after a verified durable commit.

### AM-1 app link and check-in

The device API hostname is configured in `AppEndpoint.h`. An unlinked Box with Wi-Fi and network time requests a ten-minute link code using its existing UUID. It saves and verifies the pickup token, code, Box number and expiry together in NVS before showing the code. Enter the code in the AM-1 app. The Box polls for the Owner’s claim every five seconds. Restarting resumes pickup with the saved token. When the code expires, the screen changes to **Waiting for app** while the Box checks for a claim made just before expiry.

The link screen appears on the idle home screen after eight seconds without input. Turn the dial to resume browsing, or open **Settings → AM-1 app** to see link and check-in status at any time. [Link screen preview](docs/app-link-preview.png).

After pickup, the Box verifies its operational credential in NVS, posts health to `/api/device/box/checkin` and repeats every 30 seconds while idle. It fetches config on first sync, a version or snapshot hash change, a failed fetch or a credential recheck. Group config follows the group revision. Each waiting inbox drains until it returns 204. Before acknowledging a version, it parses the allowlist and verifies the complete snapshot in two checksummed files under `/am1-box/`. The response limit is 8 KiB. An allowlist fits up to 16 people and 16 Box UUIDs total. Display names fit 24 UTF-8 bytes, matching the contact name buffer, and user IDs fit 64 bytes. If parsing fails, the Box keeps its last good allowlist, reports degraded health and retries the fetch.

On boot the Box rebuilds the lookup from the verified snapshot for its current assignment. It acknowledges a version only after all contacts fit and are saved. A skipped contact or failed save degrades health and withholds the ACK. A lower version for the same assignment is rejected. Same-version refreshes can change linked Boxes. A legacy snapshot without the current allowlist format triggers a fresh fetch before the Box can ACK, even when the config version stays the same. The Box looks up message recipients and senders by the snapshot’s user ID. An applied empty list approves nobody. The connected indicator requires a healthy report less than 75 seconds old. If POST check-in is unavailable (404, 405, 410 or 501), the Box retries check-in alone after 30–37.5 seconds, doubling the interval up to 4–5 minutes. A successful check-in restores the 30-second cadence. Servers without check-in cannot deliver fresh polling hints. Health includes the last acknowledged version and a storage band of `ok`, `low`, `full`, `missing` or `error`. Recording, playback, Wi-Fi setup, USB export and message transfers can delay check-in.

At 115200 baud, each app exchange prints an `[AM1APP]` line with its route, status, request IDs, attempt and retry delay. Read the link code on the display. Serial logs omit it in all builds. Operational credentials and pickup tokens never appear in Serial or on SD. A redirect or login page produces `app_unreachable_protected`. An empty 404 produces `app_routes_disabled`. Both pause app requests for five minutes.

### Serial controls and diagnostics

Open Serial Monitor at **115200 baud**. The `[BTN]` boot line shows the starting levels of Play (GPIO 39), Record (GPIO 38) and the dial switch. Each should be HIGH when released. In normal use, each switch logs its raw changes and the presses and releases that survive the 30 ms debounce interval. Times are milliseconds since startup. A typical tap on Play with a draft selected looks like this.

```text
[BTN] 1000 PLAY raw=LOW
[BTN] 1030 PLAY PRESS
[PLAY] play requested
[PLAY] audio started volume=50%
[BTN] 1200 PLAY raw=HIGH
[BTN] 1230 PLAY RELEASE
```

If another switch logs normally but holding Play for half a second produces no raw change, check the Play switch and its connections to GPIO 39 and GND. Repeated short pulses without a PRESS can indicate an unstable contact. After PRESS, check `[PLAY]` for a menu action, missing recording, pause or playback error. An audio start confirms the digital output started. It cannot confirm audible sound from the speaker.

Shipping builds ignore serial input. For a dedicated bench build only, add `-DAM1_BENCH_CONTROLS=1` to `compiler.cpp.extra_flags` and open Serial Monitor at **115200 baud**. Only bench builds accept these commands.

| Key | Action |
| --- | --- |
| `[` / `]` | Browse backward / forward |
| `p` | Play / pause |
| `c` | Record / finish / back; serial recording uses a second `c` to finish |
| `k` | Dial click; Done when in USB mode |
| `z` / `w` | Sleep / wake |
| `s` | SD diagnostics when audio/transfers are stopped |
| `W` | Stall the loop to check watchdog reboot on an idle, disposable bench Box only |
| `?` | Help |

During USB export on a bench build, only `k` acts on serial input. Boot logs report SD mount attempts, saved-state readiness, free internal memory and the public Box UUID; do not post private configuration files with diagnostics.

If startup restarts, capture the `[BOOT]` lines at 115200 baud. They identify Wi-Fi, identity, clock and contact initialization, along with free RAM, the largest free block and task stack low-water bytes. The reset reason and previous boot stage are printed after the SD status so a native-USB disconnect does not hide where the previous boot stopped. A successful boot ends with `[BOOT] ready`. An SD mount that succeeds at 1 MHz after a failed 4 MHz attempt uses the existing fallback; it is not a reason to format the card.

If the Box shows `Mic setup failed`, capture the `[MIC]` lines at 115200 baud. This failure occurs during I²S initialization, before the first sample. The log gives the driver result and available DMA memory before cleanup. An `ESP_ERR_NO_MEM` line followed by `[MIC] started` means a smaller buffer pair worked. The separate free internal RAM line is measured after cleanup.

Contact persistence shares a single bounded I/O workspace on the main task and verifies each saved copy in 64-byte chunks. It must not be called concurrently from a worker or USB callback. This avoids nesting two large local buffers beneath the contact-book copy on the default 8 KiB task stack. After compiling, check the actual ESP32 frames with:

```sh
python3 tests/firmware/check-contact-stack.py \
  --elf "build/$target/am1-firmware.ino.elf" \
  --objdump /PATH/TO/xtensa-esp32s3-elf-objdump
```

The frame check guards this regression; hardware low-water logs are still needed to assess complete library call depth.

### Hardware validation

The sketch compiles for the target board, and the native tests pass. They use mocked SD, USB and other hardware interfaces; they do not establish physical USB host compatibility, microphone timing, card performance, delivery between physical Boxes or power-loss behavior.

Before treating a build as ready for the boxes, test record → preview → send → receive → play, reconnect Wi-Fi, reboot with a draft and history, delete messages, and copy a WAV over USB followed by eject/Done. Verify normal messaging resumes afterward. Use a backed-up test card for migration or interrupted-power checks. The [earlier UX preview](docs/ux-r2-preview.png) illustrates the visual direction; current firmware includes later header and storage changes.

For a build that adds household voice groups, record the three-Box checks separately from native test results. [Group voice bench checklist](docs/group-voice-bench.md)

## Box-to-Box voice messages

Send, poll and delivery ACK use the same device hostname, Box UUID and operational Bearer credential as config check-in. Each Allowlist user occupies one conversation slot, even if they have multiple Boxes. The existing 16-slot limit includes archives. Reordering the Allowlist preserves a user’s draft and history. Removing a user hides them from the recipient dial. Re-adding that user restores the same slot.

The Box sends a canonical 32 kHz mono 16-bit PCM WAV lasting 0.5–60 seconds. Its upload key includes the Box UUID, recording number and CRC32 of the whole file. A 201 with a matching receipt confirms queueing. On network loss or 503, the Box retries the same file and key up to three times with increasing delays and jitter. Record cancels a pending send. A failed send keeps the draft. Admission failures display **Could not deliver**. A disabled route displays **Messages unavailable** and pauses further attempts for at least five minutes. The client honors the server’s Retry-After delay.

`LinkScheduler` shares one TLS transport across uploads, the direct inbox, app link and group sync. Uploads take priority. Between exchanges the direct inbox goes first, then app link, then one group request. Group sync waits for the first direct exchange to finish or fail. Background group failures go to Serial and retry with backoff. User send failures still appear on screen.

Direct and group transfers share 6 KiB of buffers. Group config pages over 4 KiB borrow the idle app snapshot buffer up to the existing 8 KiB limit. After checking the WAV, the uploader closes it during the TLS handshake, reopens it before writing the request and verifies the size and checksum before completing the upload. A changed file stops the transfer. The uploader reads 2 KiB from SD at a time and sends up to 1 KiB per write. It schedules the next write after 5 ms, or retries the same bytes after 10 ms if the connection is temporarily busy. This leaves the controls responsive. A fatal write error restarts the request after backoff. The 20-second inactivity timeout and 180-second attempt limit still apply.

For upload trouble, capture the `[SEND]` lines at 115200 baud. Each retry reports the failure reason, HTTP status (0 if no status was parsed), audio bytes accepted by the local connection, elapsed milliseconds, ESP and TLS errors, free internal RAM and largest free block in bytes. The final fields give the transfer stage, last transport result (`io`), number of body writes without progress (`waits`) and milliseconds since progress (`idle`). Only `[SEND] queued` confirms a matching server receipt. A health check can succeed independently of a message upload. If the receipt is missing, retry the existing draft to reuse its upload key.

A direct poll returning 204 leaves the history untouched. On a 200 the Box matches the sender’s user ID, streams the WAV to a temporary file, checks its length, format and CRC32, and verifies the bytes again from SD. It commits the file and history before sending the delivery ACK. The card filename encodes the entire server key. A replay after a lost ACK reuses the saved file and history entry, even when space is too low for a second WAV. A 404 on an ACK clears that pending ACK.

### Household groups

Create groups and change membership in the Config App. The dial lists active contacts, then saved active groups in slot order, then Settings. Saved groups stay playable at boot, offline and after a group configuration 404. Until the server confirms sending is available, recording and sending to those groups are paused. A group does not grant private sending rights. Click the dial to open history and choose a message manually. The shared group name and the sender label come from the server for this household.

In Settings → Groups, press the dial to open a conversation. Muted groups show “Muted”. Active groups start on “Mute group” or “Unmute group”. Press the dial to toggle it, or turn to browse messages newest first. Groups you left show ~ and open directly on saved messages. Press Play to listen or press the dial on a message to confirm deletion. Record returns to the list. Muting suppresses outstanding unread messages and muted arrivals from lights, reminders, global counts and autoplay. They stay unread in that group. Unmuting leaves the suppression cutoff in place. The Box saves the desired setting and its membership, revision and retry key on the card. It synchronizes before polling group audio. A newer server edit wins a conflict and a new membership discards the previous edit.

**2026-12-15 storage and transport decision.** Keep direct slots and files unchanged. Revision 1 requests use `X-AM1-Groups: 1` under `/api/device/box/groups/`. Config pages hold at most eight groups and 8,192 JSON bytes. Group names fit 64 UTF-8 bytes and incoming sender labels fit 96 bytes. Each group uses one stable slot regardless of member count. The paired archive supports 128 distinct group IDs including archives. A full index logs a group sync failure and retains the last verified generation. No slots are recycled. The Box checks each 193-byte record and 60-byte index header before replacing a generation. Interrupted writes leave the prior index readable. Direct contacts still have their own 16 slots.

Group audio streams to a temporary file. After SD verification, the Box checks the recipient period and config revision with the server before committing. A departure after this check may race the local save. The server cannot recall saved bytes. ACK retries use the delivery ID and recipient period. On restart a replay is deduplicated against local history. Group files live under `/am1-box/`, including per-group directories, period-specific draft metadata, `g-<delivery UUID>.wav` and the two group index generations. Large archives cost extra time to scan. An older server returning 404 for group configuration leaves direct messaging and local history available. Keep the compatible server running during firmware rollback, and retain the card without formatting it.

### Responsiveness regression checks

`history-performance-test.cpp` counts SD opens rather than relying on desktop timing. With 2,002 mixed/archived messages, 100 empty-contact lookups require zero opens, 100 repeated latest-message lookups require three total, 100 repeated history frames require four total, and 100 sleeping snapshots require zero. The previous implementation required 200,200 opens for the empty-contact case. Tests also cover cache invalidation after arrival, heard state, deletion and reboot. The player test prevents idle/paused audio service from querying history.

Direct and group polling wait for Wi-Fi and a clock valid for secure connections. At startup, `[NET] waiting for clock` followed by `[NET] clock ready` is normal. Waiting does not start a retry timer. If you try to send during that interval, the Box shows **Syncing clock** and keeps your draft. Press the dial again once the clock is ready.

If polling still fails, capture the `[INBOX]` and `[GROUP]` lines. They report the failed stage, clock readiness, transport errors, free internal RAM and largest free block before connection cleanup. Inbox polling waits until two seconds after the last control interaction and pauses for recording, playback, Wi-Fi setup and USB export. Physical frame times depend on SD, DNS/TLS and Wi-Fi timings.

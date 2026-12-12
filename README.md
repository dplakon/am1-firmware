# AM-1 firmware

AM-1 is a small voice-message box for family communication. Turn the dial to choose a contact, hold Record to speak, preview the draft, and click the dial to send it. Messages travel through an authenticated HTTPS relay and are saved on the device’s SD card for playback.

This repository contains the **ESP32-S3 Feather + 2.4-inch TFT FeatherWing firmware**, currently revision 6. Each box asks for a name on first run and generates its own persistent UUID and secret key. The same firmware can be installed on every box; the older ESP32 Feather V2 sketches and relay server remain separate projects. This sketch does not deploy the server.

## Device features

- Real microphone recording and speaker playback: mono, 32 kHz, 16-bit PCM WAV, up to 60 seconds per recording.
- Recording EQ reduces 375 Hz by 6 dB and boosts 3 kHz by 6 dB. A soft-knee 2:1 compressor follows the EQ, with a threshold near −18 dBFS, 12 ms attack, 120 ms release and 4 dB of fixed makeup gain.
- Message playback uses gentler EQ (−3 dB at 375 Hz, +3 dB at 3 kHz), soft-knee 1.5:1 compression at the same threshold and timing, and 1 dB of fixed makeup gain before the volume control. The effect runs during playback and supports both 32 kHz and legacy 8 kHz WAVs.
- Draft preview, retry and send. Failed sends keep the draft; very short or failed recordings preserve the previous draft.
- One contact or history item per screen, smooth antialiased monospaced text, and status messages limited to 20 characters on one header line.
- When asleep with no unread messages, a blue ring, red ball and white triangular pyramid gently animate, matching the dial, record and play controls in the marketing film's style. New messages restore the large unread count; the dial wakes the box as before.
- Message history with send/receipt dates, heard/unheard counts, individual deletion and clear history.
- Automatic playback of remaining unheard messages after the latest received message.
- First-run name entry, independent UUID and secret key, automatic relay registration, and six-digit contact invitations.
- On-device Wi-Fi selection and password entry, saved credentials, reconnect, and volume control.
- Soft dial ticks and distinct short bleeps for dial click, Record and Play; generated locally and controlled by the volume setting.
- SD-capacity-based history with bounded RAM use; no fixed 24-message limit.
- Read-only USB access to the SD card for copying recordings to a computer.
- Sleep screen with an unread count, notification bleeps on arrival and periodic reminders while idle. Volume zero mutes notifications.
- On-device contact invitations using six-digit codes, explicit acceptance, local nicknames, removal and archived conversations. Once the Box applies its first AM-1 app allowlist, the app manages pairing and the dial keeps local nicknames and history.
- Per-device UUID and relay credentials, certificate-verified HTTPS, durable receive acknowledgements and duplicate-delivery handling.

A send confirmation means the relay has queued the message, not that the other box has received or heard it. Receiving normally polls every 15 seconds while idle, with a longer retry interval after errors. The relay’s separate queue and daily rate limits still apply.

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
5. Open [`am1-firmware.ino`](am1-firmware.ino), select the board and port, and upload.

Validated library versions:

| Library | Version |
| --- | --- |
| Adafruit GFX Library | 2.0.0 |
| Adafruit ILI9341 | 1.7.0 |
| Adafruit seesaw Library | 1.7.9 |
| Adafruit BusIO | 1.17.4 |

SPI, Wire, SD, Preferences, Wi-Fi and USB support come with the ESP32 core.

Select the board and partition scheme to match the physical Feather:

| Hardware | Tools > Board | Partition Scheme | PSRAM |
| --- | --- | --- | --- |
| 8 MB flash / no PSRAM | Adafruit Feather ESP32-S3 No PSRAM | TinyUF2 8MB (2MB APP/3.7MB FATFS) | Not applicable |
| 4 MB flash / 2 MB PSRAM | Adafruit Feather ESP32-S3 2MB PSRAM | TinyUF2 4MB No OTA (2.7MB APP/960KB FATFS) | QSPI PSRAM |

The 4 MB board needs the larger **No OTA** app partition for this sketch. Recordings remain on the SD card, and the firmware does not implement over-the-air updates. The two Feather variants have the same application pin mapping; FeatherWing wiring is unchanged.

Shared board settings:

| Setting | Value |
| --- | --- |
| USB Mode | USB-OTG (TinyUSB) |
| USB CDC On Boot | Enabled |
| USB Firmware MSC On Boot | Disabled |
| Upload mode | USB-OTG CDC (TinyUSB) |
| Other settings | Board defaults; do not erase all flash for normal upgrades |

The firmware implements its own SD export interface. **USB Firmware MSC On Boot** exposes a different firmware-update interface and must remain disabled.

### First-run name and identity

The firmware contains no per-box UUID, name or access key. [`RelayEndpoint.h`](RelayEndpoint.h) contains only the shared HTTPS relay hostname and port; old `RelayConfig.h` files are ignored by the sketch.

1. On the welcome screen, turn the encoder to select a letter, click to add it, and use Record to switch character groups. Choose DELETE to correct a letter. Press Play to save your name (1–24 printable ASCII characters).
2. Connect through Wi-Fi setup if needed. A previously saved Wi-Fi network is reused.
3. The box creates a random UUID v4 and independent 256-bit access key, saves and verifies them in one NVS record, and registers with the relay over HTTPS. It retries interrupted registration using the same identity and key. Registration creates an unpaired box; it grants no permission to send to another box.
4. For manual pairing, open Settings > Contacts, show a six-digit code on one box, enter it on the other, and accept the request on the first box. Once a linked Box applies its first allowlist, manage its approved Boxes in the AM-1 app.

Names need not be unique. Names can later be changed under Settings > Contacts > My box. Normal restarts and firmware updates keep the identity; keep flash erase disabled. The saved identity is bound to the physical chip, and corrupt/foreign saved identity data fails closed instead of silently creating another account. Audio and contact slots stay on the SD card. No secret key is printed in Serial Monitor or stored on the SD card.

**Transition from the old baked-in firmware:** both boxes complete this setup once and receive new identities, even if they previously shared Parents' credentials. The existing NVS UUID is used only to recognize and migrate that box's contact file. Existing conversations, labels and drafts retain their local slots and audio; contacts become archived and must be added again under the new identities. Find old conversations under Settings > Contacts > Manage contacts (~ marks archived). Queued server messages addressed to the old identity are not forwarded to a new identity. The old server accounts are not deleted by the update. Back up the card before migration; do not erase NVS or format the card to apply this update.

Wi-Fi credentials and volume survive a normal firmware update. Network time is required for TLS certificate validation. Dates use US Central time, configured by `configTzTime()` in the sketch. Keep old private configs/backups out of Git even though the new sketch does not read them.

### Upgrading existing storage

**Back up the SD card before installing revision 6.** On first boot, the firmware imports the verified old message index, drafts, dates and volume into the SD-backed catalog. Old index files are retained as migration backups, but are not updated afterward. Older firmware will not see subsequent messages or deletions; use the pre-upgrade backup if rolling back.

The firmware does not automatically format a card, import orphan WAV files, or reset a damaged index.

## Using the box

| Screen | Turn dial | Click dial | Record | Play |
| --- | --- | --- | --- | --- |
| Contact | Choose contact or Settings | Open history | Hold to record; release to finish | Latest received message, then remaining unheard messages |
| Draft | Navigate when idle | Send | Hold to replace draft | Preview / pause |
| Sending | Locked | Locked | Cancel send, keep draft | Locked |
| History | Choose message | Open delete confirmation | Back to contacts | Play / pause selected message |
| Settings | Choose Volume, Wi-Fi, Disk, Contacts, AM-1 app or Back | Open selection | Back | — |
| Volume | Adjust in 5% steps | Done | Back | — |
| Confirmation | Choose item using the caret | Confirm selection | Cancel | — |
| USB drive | — | Done after ejecting on computer | — | — |

New recordings trim 25 ms from the start after mic warm-up and 75 ms from the end to remove Record-button noise. A 10 ms fade smooths each new edge. A recording with less than 0.5 seconds of audio after trimming is discarded. Recording stops automatically when it has enough audio for a 60-second WAV. Browsing, recording or opening history stops the contact autoplay sequence. Delete confirmations initially select Cancel. Clear history preserves unsent drafts.

Turning the dial produces a soft 16 ms damped tap. Clicking the dial, pressing Record and pressing Play produce distinct 40 ms bleeps with soft edges and an 8 ms quiet tail. Button actions wait for their cue through the main loop, then release the shared I²S interface before recording or playback begins. Releasing Record during its cue still finishes the attempted recording; short attempts preserve the previous draft. New input completes a waiting action before routing the next input. Feedback is muted at volume zero and during microphone capture and USB export. Dial ticks are skipped while message playback or relay/contact transfers remain active. No sound files are needed on the card.

### Wi-Fi

Open **Settings → Wi-Fi → Find network**. Turn to select a network and click the dial. For password entry, turn through characters and Space/Delete/Back, click to add, press Record to switch character banks, and press Play to join. The screen shows the typed password; beyond 24 characters, it shows a leading ellipsis and the last 21 characters so new input remains visible. Wi-Fi settings also offer disconnect/reconnect and forget-network actions.

### Copy recordings over USB

1. Connect the box to the computer with a USB data cable.
2. Choose **Settings → Disk → Mount USB** on the box.
3. Open the SD volume in Finder or the computer’s file manager. Its name comes from the card’s existing volume label.
4. Copy `.wav` files from `am1-net`: `rec-*.wav` are local recordings and `in-*.wav` are incoming recordings.
5. Wait for copying to finish, **eject the SD volume on the computer**, then click **Done** on the box.

The card is advertised as write-protected, and USB write requests are rejected. This exposes the existing SD filesystem, including app metadata; it does not format or rename the card. The computer may see an empty removable-drive interface outside export mode.

During export, audio, relay transfers, notifications, sleep, SD writes and display refresh are paused. The TFT and SD share SPI, so the screen stays static to prevent bus collisions. Eject disables further reads; the app remains paused until Done. Exit waits for any in-flight read before resuming app or display access. Clicking Done during a copy can interrupt that copy, so eject first. When battery-powered, disconnecting the cable also leaves the box paused until Done.

An SD card with a damaged app index can still be exported for file recovery. See the [USB screen preview](docs/usb-drive-preview.png).

## Storage and recovery

History uses an append-only catalog on the card, with four cached records and a frozen display snapshot in RAM. Latest-message and history-tail positions are indexed per contact during startup; repeated empty-contact lookups do not scan archived history. History browsing reuses its last position, and sleep snapshots and idle audio service do not look up messages on the card. It does not allocate a larger array as history grows or require PSRAM. Disk settings shows message count and actual free filesystem space in MiB, labelled MB. Startup scans the catalog and sequential browsing reuses its position; very large histories take longer to scan or clear.

Admission checks use actual free space, a **64 KiB safety reserve**, and metadata allowance. Starting a recording requires room for the full 60-second WAV, about 3.84 MB; receiving checks the incoming WAV’s actual size. When space runs out, existing audio remains available, drafts are retained, and incoming messages stay on the relay. Deleting audio frees space for later messages.

Files under `/am1-net/`:

| File | Purpose |
| --- | --- |
| `history.bin` | Immutable message records in arrival/send order |
| `card0.bin`, `card1.bin` | Verified checkpoints for committed catalog length, volume and draft state |
| `card-store.ready` | Published only after migration completes |
| `contacts0.bin`, `contacts1.bin`, `contacts.ready` | Verified per-card contact identity map, names and pending offline removals |
| `state0.bin`, `state1.bin` | Retained legacy index files; no longer updated after migration |
| `rec-*.wav`, `in-*.wav` | Local and received audio |
| `*.wav.date` | Checksummed send/receipt date; unavailable dates are not invented |
| `*.wav.heard` | Durable heard receipt |
| `*.wav.deleted` | Durable deletion receipt, also preventing duplicate re-download |

An uncommitted partial catalog tail is ignored and overwritten on retry. Receive acknowledgements follow verified storage commits. A failed checkpoint save blocks further storage changes until restart. Corrupt committed catalog data or two corrupt checkpoints produce an error instead of silently clearing history.

Deletion writes and verifies its receipt before removing audio. Clear history operates message by message: an interrupted clear leaves completed deletions intact and remaining messages available for a retry. Small catalog entries and receipts remain after deleting audio and still consume real SD space. Natural filesystem/file-size and identifier limits apply.

Date labels show local relay-acceptance time for sent messages and local receipt time for incoming messages, not the sender’s original recording time. Old messages or messages without a reliable clock/date record show **Date unavailable**.

## Development

### Repository map

| File / directory | Responsibility |
| --- | --- |
| `am1-firmware.ino` | Hardware startup, input routing, audio/network scheduling, USB mode and screen snapshots |
| `BoardConfig.h`, `RelayEndpoint.h` | Hardware constants and the shared relay hostname |
| `AppEndpoint.h`, `AppHTTP.h` | App hostname and bounded incremental HTTPS exchanges over the shared TLS slot |
| `AppProtocol.h`, `AppJson.h` | Device request bodies, response validation, storage bands and bounded JSON reader |
| `AppAllowlist.h` | Bounded snapshot allowlist parser and Box UUID lookup |
| `AppCredentials.h`, `AppSnapshotStore.h` | Hardware-bound app credentials in NVS and verified config snapshots on SD |
| `AppLink.h`, `AppLinkUI.h` | Enrollment, check-in scheduling and the band-rendered AM-1 app screen |
| `FirstRun.h`, `FirstRunUI.h`, `DeviceIdentity.h` | First-run name entry, registration and hardware-bound persistent credentials |
| `Experience.h` | UX state, draft/history navigation and playback sequencing |
| `ContactsUI.h`, `WiFiUI.h`, `ScreenStyle.h` | Screens, typography, controls and short status headers |
| `SmoothFont.h`, `SmoothFontData.h`, `tools/fonts/` | Native-size antialiased font renderer, flash atlas, source font, license and generator |
| `ContactBook.h`, `ContactProtocol.h` | Verified contact persistence, stable conversation slots and relay snapshot validation |
| `ContactManager.h`, `ContactHTTP.h`, `ContactSettingsUI.h` | Contact controls, incremental HTTPS exchanges and Settings pages |
| `IdleShapes.h` | Procedurally shaded campaign shapes for the empty sleep screen; no image assets or extra framebuffer |
| `DisplayCanvas.h` | Eight-row RGB565 rendering buffer, 5,120 bytes |
| `Storage.h` | Card-backed catalog, checkpoints, receipts and migration orchestration |
| `LegacyStorage.h`, `Manifest.h` | Legacy index reader/import support and metadata encoding |
| `MicRecorder.h`, `MicFilter.h`, `StreamingWav.h` | I²S microphone capture, filtering and durable WAV output |
| `SdPlayer.h`, `Wav.h` | WAV parsing and I²S speaker playback |
| `MessageUploader.h`, `MessageReceiver.h`, `RelayTransport.h` | Incremental authenticated HTTPS transfers and receive acknowledgement |
| `WiFiModel.h`, `WiFiSettings.h`, `DeviceIdentity.h` | Network setup, saved credentials and persistent device identity |
| `MessageAlert.h`, `ControlSound.h`, `NotificationSound.h` | Unread-message reminders, control feedback and shared generated-audio output |
| `USBDrive.h`, `ReadOnlyBlocks.h` | Read-only mass-storage callbacks and bounded raw-sector reads |
| `tests/firmware/` | Native C++ regression tests and hardware/filesystem mocks |
| `BUILD.txt` | Last recorded board build size and validation results |

Normal audio, SD and display work runs through the main loop. A microphone worker drains I²S into a 32 KiB PCM queue (24 or 16 KiB if contiguous RAM is limited); it does not access the filesystem. The queue retains the final 75 ms for trimming, and the WAV writer holds just the 10 ms fade. USB callbacks access SD only in the dedicated export mode. Screen snapshots prevent incoming state changes from tearing the band-rendered UI.

### Build and upload with Arduino CLI

These commands assume `arduino-cli` is on your PATH and you are in the repository root. Configure its sketchbook/library directory to match Arduino IDE if you use both tools.

```sh
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.12
arduino-cli lib install "Adafruit GFX Library@2.0.0" "Adafruit ILI9341@1.7.0" "Adafruit seesaw Library@1.7.9" "Adafruit BusIO@1.17.4"

arduino-cli compile \
  --fqbn esp32:esp32:adafruit_feather_esp32s3_nopsram \
  --build-path build .

arduino-cli board list
```

To upload, substitute the box’s actual port:

```sh
arduino-cli upload \
  --fqbn esp32:esp32:adafruit_feather_esp32s3_nopsram \
  --port /dev/cu.YOUR_DEVICE \
  --input-dir build .
```

For the **4 MB flash / 2 MB PSRAM** board, use `--fqbn esp32:esp32:adafruit_feather_esp32s3:PartitionScheme=tinyuf2_noota,PSRAM=enabled` for both compile and upload. Recompile when switching board types; an 8 MB build places TinyUF2 at `0x410000`, beyond the end of a 4 MB chip. Do not work around this by declaring more flash than the physical board has.

Use a separate build directory for simultaneous builds. Uploading is a separate step from compiling; the test/build commands do not flash a device.

### Run native tests

Requirements: Python 3, `clang++` with C++17 and UndefinedBehaviorSanitizer support, the installed Adafruit GFX source, and OpenSSL development headers/libraries for the contact UI/controller test. Set `OPENSSL_PREFIX` if OpenSSL is outside `/opt/homebrew/opt/openssl`. On macOS, the compiler comes with Xcode Command Line Tools. No board, relay credentials or live relay is needed.

```sh
python3 tests/firmware/run-cloud-s3-ux-tests.py \
  --libraries "$HOME/Maker/libraries"
```

Change `--libraries` to your Arduino sketchbook’s `libraries` directory. It defaults to `~/Maker/libraries` and supports both root-level and `src/` GFX layouts. Tests build into temporary directories and do not modify a real SD card.

The native suites cover UX/playback, display-band parity, persistent state/identity, deletion/recovery, dates, USB block boundaries, USB lifecycle/read-only behavior, SD-backed history, and one-minute streaming WAV limits. Storage coverage includes 2,026 messages, migration retry, browsing both ways, restart, free-space rejection, partial writes, heard-save failures, duplicate delivery, interrupted clear, frozen frames and corrupt-index rejection.

`tests/firmware/app-link-test.cpp` drives the app client through a scripted ESP-TLS adapter and the in-memory NVS and SD mocks. It covers the UI frame, credential rotation and read-back, torn/corrupt snapshots, ACK replay after reboot, health fields, storage bands, request pacing and credential isolation. It opens no sockets.

The display suite also checks the empty sleep animation at several poses, its 12-second loop, band clipping, and absence on awake/unread screens. [Animated preview](docs/idle-shapes-preview.gif) comes from the actual C++ renderer at the existing 150 ms display cadence. Animation uses the frozen frame timestamp and the existing eight-row buffer; each band calculates only its visible shaded pixels. It does not access SD, allocate memory or change audio/network scheduling. Physical frame timing still needs checking on a box.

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

The sibling relay project’s `npm test` also runs `tests/firmware/relay-client.cpp` over local HTTPS against the real relay handler and a temporary database, including a full one-minute message and failed-transfer recovery. It requires Node 22 and OpenSSL development headers; it never contacts production.

For UI edits, keep important text readable at 320×240, status phrases at **20 characters or fewer**, and rendering independent of filesystem access during USB export. For storage or transport edits, preserve the rule that incoming messages are acknowledged only after a verified durable commit.

### AM-1 app link and check-in

Before bench testing, set the public device API hostname in `AppEndpoint.h`. After first-run relay setup, an unlinked Box with Wi-Fi and network time requests a ten-minute link code using its existing UUID. It saves and verifies the pickup token, code, Box number and expiry together in NVS before showing the code. Enter the code in the AM-1 app. The Box polls for the Owner’s claim every five seconds. Restarting resumes pickup with the saved token. When the code expires, the screen changes to **Waiting for app** while the Box checks for a claim made just before expiry.

The link screen appears on the idle home screen after eight seconds without input. Turn the dial to resume browsing, or open **Settings → AM-1 app** to see link and check-in status at any time. [Link screen preview](docs/app-link-preview.png).

After pickup, the Box verifies its operational credential in NVS, fetches config immediately and polls again every 30 seconds. Before acknowledging a version, it parses the allowlist and verifies the complete snapshot in two checksummed files under `/am1-net/`. The response limit is 8 KiB. An allowlist fits up to 16 people and 16 Box UUIDs total. Display names fit 24 UTF-8 bytes, matching the contact name buffer, and user IDs fit 64 bytes. If parsing fails, the Box keeps its last good allowlist, reports degraded health and retries the fetch.

On boot the Box rebuilds the lookup from the verified snapshot for its current assignment and re-ACKs the saved version. An older snapshot triggers a fresh fetch before the Box can ACK, even when the config version stays the same. The Box enforces that lookup on incoming relay audio and pairing as soon as it applies or recovers the snapshot. An applied empty list approves nobody. A linked Box sends health every ten seconds while idle, online and synchronized to UTC. Health includes the last acknowledged version and a storage band of `ok`, `low`, `full`, `missing` or `error`. Recording, playback, setup, USB export and relay transfers can delay check-in.

At 115200 baud, each app exchange prints an `[AM1APP]` line with its route, status, request IDs, attempt and retry delay. A separate USB bench line prints the issued link code and Box number. App and relay secrets never appear in Serial or on SD. A redirect or login page produces `app_unreachable_protected`. An empty 404 produces `app_routes_disabled`. Both pause app requests for five minutes.

### Serial controls and diagnostics

Open Serial Monitor at **115200 baud**. These commands help test without the physical controls:

| Key | Action |
| --- | --- |
| `[` / `]` | Browse backward / forward |
| `p` | Play / pause |
| `c` | Record / finish / back; serial recording uses a second `c` to finish |
| `k` | Dial click; Done when in USB mode |
| `z` / `w` | Sleep / wake |
| `s` | SD diagnostics when audio/transfers are stopped |
| `?` | Help |

During USB export, only `k` acts on serial input. Boot logs report SD mount attempts, saved-state readiness, free internal memory and relay identity information; do not post private configuration files with diagnostics.

If startup restarts, capture the `[BOOT]` lines at 115200 baud. They identify Wi-Fi, identity, clock and contact initialization, along with free RAM, the largest free block and task stack low-water bytes. The reset reason and previous boot stage are printed after the SD status so a native-USB disconnect does not hide where the previous boot stopped. A successful boot ends with `[BOOT] ready`. An SD mount that succeeds at 1 MHz after a failed 4 MHz attempt uses the existing fallback; it is not a reason to format the card.

Contact persistence shares a single 1,487-byte I/O workspace on the main task and verifies each saved copy in 64-byte chunks. It must not be called concurrently from a worker or USB callback. This avoids nesting two large local buffers beneath the contact-book copy on the default 8 KiB task stack. After compiling, check the actual ESP32 frames with:

```sh
python3 tests/firmware/check-contact-stack.py \
  --elf build/am1-firmware.ino.elf \
  --objdump /PATH/TO/xtensa-esp32s3-elf-objdump
```

The frame check guards this regression; hardware low-water logs are still needed to assess complete library call depth.

### Hardware validation

The sketch compiles for the target board, and the native tests pass. They use mocked SD, USB and other hardware interfaces; they do not establish physical USB host compatibility, microphone timing, card performance, live relay delivery or power-loss behavior.

Before treating a build as ready for the boxes, test record → preview → send → receive → play, reconnect Wi-Fi, reboot with a draft and history, delete messages, and copy a WAV over USB followed by eject/Done. Verify normal messaging resumes afterward. Use a backed-up test card for migration or interrupted-power checks. The [earlier UX preview](docs/ux-r2-preview.png) illustrates the visual direction; current firmware includes later header and storage changes.

## Recording duration (revision 5)

Both S3 boxes support recordings up to 60 seconds at the existing 32 kHz / 16-bit mono quality. The maximum WAV is 3,840,044 bytes, below the relay's standard 4.5 MB request/response ceiling. Capture still streams to SD through the same bounded queue; longer recordings do not require PSRAM or a larger capture buffer. `AudioLimits.h` defines the shared recording, storage validation and protocol limits, and the timer displays `1:00`.

The card must have room for a full one-minute WAV plus the existing reserve and metadata allowance before capture starts. The full transfer timeout is three minutes; a stalled connection still times out after 20 seconds. The relay and both boxes must be updated to accept one-minute messages. Old 20-second messages remain supported. Use the shared firmware and keep flash erase disabled to retain each box's saved identity.

The relay update in `../relay/` was migrated and deployed to CodeMom on December 1, 2026. Live tests verified full 60-second audio in both directions. Update both boxes to the current firmware before using longer messages; no hardware was flashed during the relay deployment.


## Contact management (revision 6)

Built on `codex/contact-management`. **The relay changes in `../relay/` were migrated and deployed on December 1, 2026 and are ready for this firmware.** Live contact and one-minute audio tests passed; physical box verification remains. The firmware needs the new contact endpoint and sender-UUID audio headers. Older firmware continues to work with its original partner after the relay upgrade, but cannot manage additional contacts.

A linked Box with an applied app allowlist shows **Managed in AM-1 app** under **Settings → Contacts**. It automatically accepts incoming relay pairing requests from approved Box UUIDs. Other requests stay off the dial. Audio from other senders is discarded before the Box opens a WAV or signals an arrival. A verified discard receipt lets the relay advance its queue. Removing a UUID archives its conversation, including saved audio and local nickname. Re-adding the same UUID restores its slot. A replacement Box gets its own slot if capacity permits.

Unlinked Boxes and linked Boxes awaiting their first applied snapshot use the manual controls in **Settings → Contacts**.

- **Add contact → Show my code:** displays a random six-digit code for ten minutes. Clicking New generates a fresh code.
- **Add contact → Enter a code:** turn to set each digit, click Next, then Find after the sixth digit. Record goes back one digit. Confirm the displayed box name with Send request.
- **Requests:** shows incoming and outgoing requests. The receiving box chooses Accept or Decline; the sender can cancel. Requests expire after 24 hours. Entering a code alone never enables messaging.
- **Manage contacts:** open history, assign a local nickname, or remove a contact. Removed entries are marked `~` and remain accessible as archived history. Removal defaults to Cancel and requires confirmation.
- **My box:** shows this box's UUID and name. Click Rename to change its name on the relay. In either name editor, turn/click to enter characters, Record changes character banks, Play saves, and the Back entry cancels. Names are limited to 24 printable characters.

Manual pairing requires no parent PIN. Anyone with the controls can approve requests in this mode. New requests wake the screen with a notice and appear on the Settings tile and Contacts settings item. The main list shows active contacts followed by Settings. Each contact has its own draft, history, received/heard counts and playback sequence; unread notifications cover active contacts only.

Removal immediately archives the contact locally and durably queues a relay disconnect, even offline. Once synchronized, the relay disconnects both boxes, cancels requests between them and drops their undelivered audio. Already downloaded recordings and unsent drafts stay on the card. A transfer already in progress may complete. Reconnecting requires a fresh invitation and approval; the same UUID regains its previous conversation and local nickname. Local nicknames do not rename the other person's box. If an old draft was already queued before disconnection and that queue entry was canceled, retrying it after reconnecting shows "Record again to send"; it cannot silently resurrect canceled delivery.

This no-PSRAM prototype supports **16 distinct contact identities including archives** and **eight pending requests per box**. Slots are never reassigned to another UUID, so older recordings cannot move to a different person's history. Reconnecting a known box does not consume another slot. Contact state lives beside history on the SD card and is bound to the owning device UUID; do not swap cards between boxes. Corrupt contact metadata fails closed rather than recreating an empty contact map.

Existing Parents/Cecilia configurations bootstrap slot zero using the existing peer UUID. Old single-draft metadata is read and migrated to a versioned multi-contact format without changing WAV paths, dates, volume or UUIDs. New firmware accepts the old format; older firmware cannot read newly written revision-6 metadata. Keep a pre-upgrade SD backup for rollback.

Contact operations share the existing single TLS connection budget with audio delivery. They poll about every 15 seconds when idle and pause for recording, playback, Wi-Fi setup and USB export. Font and audio buffer sizes are unchanged; contact state, UI snapshots and the bounded HTTP parser add about 25 KiB of static RAM. Physical timing still needs verification on both boxes.

[Contact screen preview](docs/contact-management-preview.png) is generated by the actual C++ renderer. Tests cover stable slot mapping despite reordered snapshots, legacy draft migration, separate conversations and autoplay, offline removal/reboot, failed writes and corrupt metadata, six-digit entry and all twelve contact pages. Relay tests additionally cover real firmware HTTPS requests, approval/revocation, expired/consumed codes, attempt limits, retries and receiving a third box's one-minute recording into the correct conversation.

Additional boxes self-register through the first-run screen. The sibling relay must support `/api/register`; see its README for deployment and enrollment limits. The older developer provisioning scripts are legacy tools, not part of the current setup flow.

### Responsiveness regression checks

`history-performance-test.cpp` counts SD opens rather than relying on desktop timing. With 2,002 mixed/archived messages, 100 empty-contact lookups require zero opens, 100 repeated latest-message lookups require three total, 100 repeated history frames require four total, and 100 sleeping snapshots require zero. The previous implementation required 200,200 opens for the empty-contact case. Tests also cover cache invalidation after arrival, heard state, deletion and reboot. The player test prevents idle/paused audio service from querying history.

Passive contact/inbox polling waits until two seconds after the last control interaction. Explicit contact commands and sends remain immediate. The existing 15-second polling cadence otherwise remains; first-run registration stops once confirmed. This limits network work during navigation but does not establish a hardware frame-time guarantee: SD, DNS/TLS and Wi-Fi timings still depend on the device and network.

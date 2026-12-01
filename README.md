# AM-1 firmware

AM-1 is a small voice-message box for family communication. Turn the dial to choose a contact, hold Record to speak, preview the draft, and click the dial to send it. Messages travel through an authenticated HTTPS relay and are saved on the device’s SD card for playback.

This repository contains the **ESP32-S3 Feather + 2.4-inch TFT FeatherWing firmware**, currently revision 5. The current configuration is the **Parents** box, paired with **Cecilia**. Both boxes now use ESP32-S3 hardware. Keep each box’s own private pairing configuration when building; the older ESP32 Feather V2 sketches and relay server remain separate projects. This sketch does not deploy the server.

## Device features

- Real microphone recording and speaker playback: mono, 32 kHz, 16-bit PCM WAV, up to 60 seconds per recording.
- Draft preview, retry and send. Failed sends keep the draft; very short or failed recordings preserve the previous draft.
- One contact or history item per screen, smooth antialiased monospaced text, and status messages limited to 20 characters on one header line.
- When asleep with no unread messages, a blue ring, red ball and white triangular pyramid gently animate, matching the dial, record and play controls in the marketing film's style. New messages restore the large unread count; the dial wakes the box as before.
- Message history with send/receipt dates, heard/unheard counts, individual deletion and clear history.
- Automatic playback of remaining unheard messages after the latest received message.
- On-device Wi-Fi selection and password entry, saved credentials, reconnect, and volume control.
- SD-capacity-based history with bounded RAM use; no fixed 24-message limit.
- Read-only USB access to the SD card for copying recordings to a computer.
- Sleep screen with an unread count, notification bleeps on arrival and periodic reminders while idle. Volume zero mutes notifications.
- Per-device UUID and relay credentials, certificate-verified HTTPS, durable receive acknowledgements and duplicate-delivery handling.

A send confirmation means the relay has queued the message, not that the other box has received or heard it. Receiving normally polls every 15 seconds while idle, with a longer retry interval after errors. The relay’s separate queue and daily rate limits still apply.

## Hardware

The supported target is **Adafruit Feather ESP32-S3, 8 MB flash / no PSRAM**, with **Adafruit 2.4-inch TFT FeatherWing v2 (#3315)** stacked onto it. Other parts are an SPH0645 I²S microphone, MAX98357A I²S amplifier and speaker, a seesaw rotary encoder, Record/Play buttons, and a FAT16/FAT32 SD card in the FeatherWing slot.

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
4. Supply a private `RelayConfig.h` as described below.
5. Open [`am1-firmware.ino`](am1-firmware.ino), select the board and port, and upload.

Validated library versions:

| Library | Version |
| --- | --- |
| Adafruit GFX Library | 2.0.0 |
| Adafruit ILI9341 | 1.7.0 |
| Adafruit seesaw Library | 1.7.9 |
| Adafruit BusIO | 1.17.4 |

SPI, Wire, SD, Preferences, Wi-Fi and USB support come with the ESP32 core.

Use these board settings:

| Setting | Value |
| --- | --- |
| Board | Adafruit Feather ESP32-S3 No PSRAM |
| USB Mode | USB-OTG (TinyUSB) |
| USB CDC On Boot | Enabled |
| USB Firmware MSC On Boot | Disabled |
| Upload mode | USB-OTG CDC (TinyUSB) |
| Other settings | Board defaults; do not erase all flash for normal upgrades |

The firmware implements its own SD export interface. **USB Firmware MSC On Boot** exposes a different firmware-update interface and must remain disabled.

### Pairing configuration

[`RelayConfig.example.h`](RelayConfig.example.h) contains placeholders. A fresh checkout can compile with those placeholders, but cannot exchange messages until provisioned.

Create a local, ignored `RelayConfig.h` using the same structure, supplying:

- Relay hostname and HTTPS port `443`.
- This box’s UUID and its paired box’s UUID.
- This box’s 64-character hexadecimal relay token.

The relay must recognize that identity, token and pairing. Relay provisioning happens outside this repository. Retain the existing private file when updating an already provisioned device; do not reuse one box’s credentials on another. The firmware persists the device UUID and rejects a conflicting configured identity.

[`ContactConfig.h`](ContactConfig.h) sets the displayed peer name; changing that label does not change the server pairing. Wi-Fi credentials and volume do not need re-entering after a normal firmware update. Network time is needed for TLS certificate validation. Dates currently use US Central time, configured by `configTzTime()` in the sketch.

`RelayConfig.h`, build outputs and export archives are ignored by Git. Never commit a populated credential file.

### Upgrading existing storage

**Back up the SD card before installing revision 5.** On first boot, the firmware imports the verified old message index, drafts, dates and volume into the SD-backed catalog. Old index files are retained as migration backups, but are not updated afterward. Older firmware will not see subsequent messages or deletions; use the pre-upgrade backup if rolling back.

The firmware does not automatically format a card, import orphan WAV files, or reset a damaged index.

## Using the box

| Screen | Turn dial | Click dial | Record | Play |
| --- | --- | --- | --- | --- |
| Contact | Choose contact or Settings | Open history | Hold to record; release to finish | Latest received message, then remaining unheard messages |
| Draft | Navigate when idle | Send | Hold to replace draft | Preview / pause |
| Sending | Locked | Locked | Cancel send, keep draft | Locked |
| History | Choose message | Open delete confirmation | Back to contacts | Play / pause selected message |
| Settings | Choose Volume, Wi-Fi, Disk or Back | Open selection | Back | — |
| Volume | Adjust in 5% steps | Done | Back | — |
| Confirmation | Choose item using the caret | Confirm selection | Cancel | — |
| USB drive | — | Done after ejecting on computer | — | — |

A recording shorter than 0.5 seconds is discarded. Recording stops automatically at 60 seconds. Browsing, recording or opening history stops the contact autoplay sequence. Delete confirmations initially select Cancel. Clear history preserves unsent drafts.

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

History uses an append-only catalog on the card, with four cached records and a frozen display snapshot in RAM. It does not allocate a larger array as history grows or require PSRAM. Disk settings shows message count and actual free filesystem space in MiB, labelled MB. Startup scans the catalog and sequential browsing reuses its position; very large histories take longer to scan or clear.

Admission checks use actual free space, a **64 KiB safety reserve**, and metadata allowance. Starting a recording requires room for the full 60-second WAV, about 3.84 MB; receiving checks the incoming WAV’s actual size. When space runs out, existing audio remains available, drafts are retained, and incoming messages stay on the relay. Deleting audio frees space for later messages.

Files under `/am1-net/`:

| File | Purpose |
| --- | --- |
| `history.bin` | Immutable message records in arrival/send order |
| `card0.bin`, `card1.bin` | Verified checkpoints for committed catalog length, volume and draft state |
| `card-store.ready` | Published only after migration completes |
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
| `BoardConfig.h`, `ContactConfig.h` | Hardware constants and peer display label |
| `Experience.h` | UX state, draft/history navigation and playback sequencing |
| `ContactsUI.h`, `WiFiUI.h`, `ScreenStyle.h` | Screens, typography, controls and short status headers |
| `SmoothFont.h`, `SmoothFontData.h`, `tools/fonts/` | Native-size antialiased font renderer, flash atlas, source font, license and generator |
| `IdleShapes.h` | Procedurally shaded campaign shapes for the empty sleep screen; no image assets or extra framebuffer |
| `DisplayCanvas.h` | Eight-row RGB565 rendering buffer, 5,120 bytes |
| `Storage.h` | Card-backed catalog, checkpoints, receipts and migration orchestration |
| `LegacyStorage.h`, `Manifest.h` | Legacy index reader/import support and metadata encoding |
| `MicRecorder.h`, `MicFilter.h`, `StreamingWav.h` | I²S microphone capture, filtering and durable WAV output |
| `SdPlayer.h`, `Wav.h` | WAV parsing and I²S speaker playback |
| `MessageUploader.h`, `MessageReceiver.h`, `RelayTransport.h` | Incremental authenticated HTTPS transfers and receive acknowledgement |
| `WiFiModel.h`, `WiFiSettings.h`, `DeviceIdentity.h` | Network setup, saved credentials and persistent device identity |
| `MessageAlert.h`, `NotificationSound.h` | Unread-message reminders and generated audio |
| `USBDrive.h`, `ReadOnlyBlocks.h` | Read-only mass-storage callbacks and bounded raw-sector reads |
| `tests/firmware/` | Native C++ regression tests and hardware/filesystem mocks |
| `BUILD.txt` | Last recorded board build size and validation results |

Normal audio, SD and display work runs through the main loop. A microphone worker drains I²S into a bounded queue; it does not access the filesystem. USB callbacks access SD only in the dedicated export mode. Screen snapshots prevent incoming state changes from tearing the band-rendered UI.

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

Use a separate build directory for simultaneous builds. Uploading is a separate step from compiling; the test/build commands do not flash a device.

### Run native tests

Requirements: Python 3, `clang++` with C++17 and UndefinedBehaviorSanitizer support, and the installed Adafruit GFX source. On macOS, the compiler comes with Xcode Command Line Tools. No board, relay credentials or live relay is needed.

```sh
python3 tests/firmware/run-cloud-s3-ux-tests.py \
  --libraries "$HOME/Maker/libraries"
```

Change `--libraries` to your Arduino sketchbook’s `libraries` directory. It defaults to `~/Maker/libraries` and supports both root-level and `src/` GFX layouts. Tests build into temporary directories and do not modify a real SD card.

The nine suites cover UX/playback, display-band parity, persistent state/identity, deletion/recovery, dates, USB block boundaries, USB lifecycle/read-only behavior, SD-backed history, and one-minute streaming WAV limits. Storage coverage includes 2,026 messages, migration retry, browsing both ways, restart, free-space rejection, partial writes, heard-save failures, duplicate delivery, interrupted clear, frozen frames and corrupt-index rejection.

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

### Hardware validation

The sketch compiles for the target board, and the native tests pass. They use mocked SD, USB and other hardware interfaces; they do not establish physical USB host compatibility, microphone timing, card performance, live relay delivery or power-loss behavior.

Before treating a build as ready for the boxes, test record → preview → send → receive → play, reconnect Wi-Fi, reboot with a draft and history, delete messages, and copy a WAV over USB followed by eject/Done. Verify normal messaging resumes afterward. Use a backed-up test card for migration or interrupted-power checks. The [earlier UX preview](docs/ux-r2-preview.png) illustrates the visual direction; current firmware includes later header and storage changes.

## Recording duration (revision 5)

Both S3 boxes support recordings up to 60 seconds at the existing 32 kHz / 16-bit mono quality. The maximum WAV is 3,840,044 bytes, below the relay's standard 4.5 MB request/response ceiling. Capture still streams to SD through the same bounded queue; longer recordings do not require PSRAM or a larger capture buffer. `AudioLimits.h` defines the shared recording, storage validation and protocol limits, and the timer displays `1:00`.

The card must have room for a full one-minute WAV plus the existing reserve and metadata allowance before capture starts. The full transfer timeout is three minutes; a stalled connection still times out after 20 seconds. The relay and both boxes must be updated to accept one-minute messages. Old 20-second messages remain supported. Keep each box's private pairing configuration when flashing.

The prepared relay update is in `../relay/`. It has **not been deployed**. See that project’s README for the database migration and deployment order. Until then, keep sent recordings within the existing 20-second relay limit.

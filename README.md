# AM-1 S3 UX — revision 3

Separate firmware for the Parents box: Adafruit ESP32-S3 Feather **8 MB flash / no PSRAM** and 2.4-inch TFT FeatherWing v2. The original AM1_Cloud_S3 and Cecilia firmware remain unchanged.

## Install

Open `am1-firmware.ino` from this repository’s `am1-firmware` folder in Arduino IDE, choose **Adafruit Feather ESP32-S3 No PSRAM**, select the Parents box port and upload. Keep the packaged headers beside the sketch. Use ESP32 core 3.3.12, Adafruit ILI9341, GFX, seesaw and BusIO libraries. Keep the usual USB CDC/USB-OTG board defaults and do not erase flash.

The local, ignored RelayConfig.h retains this box's identity and pairing. For a fresh clone, supply your private RelayConfig.h locally; RelayConfig.example.h contains placeholders. Do not share the private file or install the Parents configuration on Cecilia. Saved Wi-Fi, volume, drafts and `/am1-net/` messages use the existing format. Backing up the SD card before testing is recommended. The original firmware can be uploaded again without changing the data format.

## Controls

- Turn the dial clockwise to advance; counterclockwise to go back. Each contact, history message and settings item gets its own page.
- On a contact, hold Record to capture; release to finish. Maximum 20 seconds. Very short or failed recordings preserve the previous draft.
- On a draft: Play previews, dial click sends, hold Record to try again. Failed sends retain the draft. Record cancels an active upload.
- On a contact without a draft: Play starts the latest received message, then continues through remaining unheard messages, newest first. Play pauses/resumes. Turning, recording or entering history ends that sequence.
- Dial click on a contact opens history. Turn to browse messages; Play listens to the selected message only. Dial click opens deletion confirmation; Cancel is selected initially. Record returns to contacts.
- Turn past the contact to Settings. Volume, Wi-Fi, Disk and Back each have a separate page. Disk shows the local message count and opens a caret menu with Mount USB, Clear history and Back. Drafts are preserved.
- Wi-Fi: turn to choose an action or network. For passwords, turn through characters and Space/Delete/Back, click to add, Record switches character banks and Play joins. Network names wrap to two lines; passwords remain masked (character count only).
- Sleep displays the new-message count; a nonzero count blinks. The dial wakes the screen. Existing notification bleeps and Wi-Fi reconnect behavior remain.

Disk displays message capacity, not free filesystem space.

## Readability

320×240 black display, large monospaced titles, 2× body text and button hints, green connection/microphone accents and yellow unread/notice highlights. Only supplementary headings/status use the small font. Status messages use brief phrases of at most 20 characters on a single top-header line. The renderer also caps future status text at 20 characters, using an ellipsis as a fallback. Serial Monitor retains hardware and transfer diagnostics.

## Validation

Compiled for the exact no-PSRAM S3 target. Native tests exercise autoplay/pause, draft and history isolation, settings/back navigation, button debounce, persistent identity/state, delete recovery and failed writes. Actual Adafruit GFX output is compared pixel-for-pixel between a full framebuffer and the device's eight-row buffer. Hardware upload, microphone release timing, display readability in person and live relay playback still need testing on the box.

Run native checks from the repository: `python3 tests/firmware/run-cloud-s3-ux-tests.py`.

## Revision 2

- Larger top headers; history breadcrumb includes the contact. SEL replaces SELECT.
- Zero-new badge hidden; heard count remains visible.
- Wi-Fi actions/network results and destructive confirmations use caret lists.
- Transient notices replace the header in yellow for roughly 2.2 seconds.
- History titles show the send/receipt date, with time below. Central time (US daylight saving rules) is configured in the sketch. Incoming dates indicate receipt on this box, not the sender’s recording time; sent dates indicate relay acceptance.
- Old messages, unsynchronized clocks, or missing/corrupt optional date metadata show Date unavailable. No historical timestamps are invented.
- Dates are checksummed `.wav.date` sidecars. The original message index and WAVs are unchanged, allowing the original firmware to read messages. Sidecars can remain after deleting their audio.

Screen previews: [Revision 2](docs/ux-r2-preview.png).

## Read-only USB drive (revision 3)

1. Upload this firmware to the Parents ESP32-S3. Arduino settings: **USB Mode: USB-OTG (TinyUSB)**, **USB CDC On Boot: Enabled**, **USB Firmware MSC On Boot: Disabled** (the last setting exposes a different firmware-update drive and must stay disabled).
2. Connect the Feather’s USB port to the computer with a data-capable cable.
3. On the box, select **Settings → Disk → Mount USB**. This also works if you connect the cable after entering this mode.
4. Open the SD card volume in Finder or your computer’s file manager. Its name comes from the card’s existing volume label. Copy `.wav` files from the `am1-net` folder. `rec-*.wav` files are local recordings; `in-*.wav` files are incoming recordings. Other SD files are also visible; `.date`, `.deleted` and `.bin` files are app metadata.
5. Wait for copies to finish, **eject the SD volume on the computer**, then click the dial (**Done**) on the box. Normal messaging resumes. If using battery power and you disconnect the cable instead, click Done to leave USB mode. Clicking Done before a copy finishes can interrupt that copy, so eject first.

The card is advertised as write-protected, and the firmware rejects USB write requests. This mode does not format or rename the SD card. Saved drafts/history/volume are flushed before export when the app index is healthy. A card with a damaged app index can still be exported to recover its files. Computers may show an empty removable-drive interface outside USB mode; the SD card is exposed only after choosing Mount USB.

While exported, recording, playback, relay transfers, notification bleeps, sleep, filesystem writes and display refresh are paused. The screen stays on the USB instructions. The TFT and SD share SPI, so a static screen prevents bus collisions. USB reads are serialized; exit waits for any in-flight read to finish before allowing app or display I/O. Host eject disables further reads but keeps the app paused until Done. Re-enter Mount USB for another session.

Tested with native USB callback mocks (write rejection, eject, in-flight reads, partial/cross-sector reads, out-of-range requests and read failures) and compiled for the S3 target. Actual Finder/Windows enumeration, copying and eject still require a physical-box check. Suggested check: copy a WAV, play the copy, verify a computer write is rejected, eject/Done, then record and receive a message again.

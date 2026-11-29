# AM-1 S3 UX — revision 2

Separate firmware for the Parents box: Adafruit ESP32-S3 Feather **8 MB flash / no PSRAM** and 2.4-inch TFT FeatherWing v2. The original AM1_Cloud_S3 and Cecilia firmware remain unchanged.

## Install

Copy the root `.ino` and `.h` files into a folder named `AM1_Cloud_S3_UX` (Arduino requires this folder name), then open `AM1_Cloud_S3_UX.ino` in Arduino IDE, choose **Adafruit Feather ESP32-S3 No PSRAM**, select the Parents box port and upload. Keep the packaged headers beside the sketch. Use ESP32 core 3.3.12, Adafruit ILI9341, GFX, seesaw and BusIO libraries. Keep the usual USB CDC/USB-OTG board defaults and do not erase flash.

The local, ignored RelayConfig.h retains this box's identity and pairing. For a fresh clone, supply your private RelayConfig.h locally; RelayConfig.example.h contains placeholders. Do not share the private file or install the Parents configuration on Cecilia. Saved Wi-Fi, volume, drafts and `/am1-net/` messages use the existing format. Backing up the SD card before testing is recommended. The original firmware can be uploaded again without changing the data format.

## Controls

- Turn the dial clockwise to advance; counterclockwise to go back. Each contact, history message and settings item gets its own page.
- On a contact, hold Record to capture; release to finish. Maximum 20 seconds. Very short or failed recordings preserve the previous draft.
- On a draft: Play previews, dial click sends, hold Record to try again. Failed sends retain the draft. Record cancels an active upload.
- On a contact without a draft: Play starts the latest received message, then continues through remaining unheard messages, newest first. Play pauses/resumes. Turning, recording or entering history ends that sequence.
- Dial click on a contact opens history. Turn to browse messages; Play listens to the selected message only. Dial click opens deletion confirmation; Cancel is selected initially. Record returns to contacts.
- Turn past the contact to Settings. Volume, Wi-Fi, Disk and Back each have a separate page. Disk shows the local message count and opens the existing clear-history confirmation. Drafts are preserved.
- Wi-Fi: turn to choose an action or network. For passwords, turn through characters and Space/Delete/Back, click to add, Record switches character banks and Play joins. Network names wrap to two lines; passwords remain masked (character count only).
- Sleep displays the new-message count; a nonzero count blinks. The dial wakes the screen. Existing notification bleeps and Wi-Fi reconnect behavior remain.

The Figma USB “Mount” action is not implemented in this release. Extracting files still requires removing the SD card with power off. Disk displays message capacity, not free filesystem space.

## Readability

320×240 black display, large monospaced titles, 2× body text and button hints, green connection/microphone accents and yellow unread/notice highlights. Only supplementary headings/status use the small font. Long status messages wrap across two lines; exceptionally long messages end with an ellipsis. Actual error details remain available in Serial Monitor.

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

# Five-box pilot

Test the same family image you plan to ship. It uses plaintext NVS and signed OTA. Anyone with access to a flash dump could recover the Wi-Fi password or device credential. The SD card contains unencrypted recordings. Use test credentials during hardware checks.

## Before updating Box 1

Record the revision, target, application SHA-256 and release sequence. Check that the release service has no unintended higher-sequence offer. Use the same network, volume and SD card model for both builds. Record baseline behavior on the current firmware first.

- Time three cold boots from power-on to responsive controls, then to online status.
- Turn the dial ten detents in each direction during idle polling and playback. Check for missed turns, delays or display flicker.
- Make five short recordings starting speech on button-down. Compare first syllable, release-to-preview delay, clipping and gaps. Repeat with a full minute of audio.
- Record any resets, delays or missed inputs. Reproduce unexpected changes on the previous image before attributing them to firmware.

## Build and inspect

For the 4 MB Feather with PSRAM, run from the sketch directory. Use the README settings for the 8 MB board instead.

```sh
fqbn=esp32:esp32:adafruit_feather_esp32s3:PartitionScheme=min_spiffs,PSRAM=enabled
arduino-cli compile --jobs 4 --fqbn "$fqbn" \
  --build-property 'compiler.c.elf.extra_flags=-Wl,--wrap=nvs_flash_init' \
  --build-property 'compiler.cpp.extra_flags=-DAM1_FIRMWARE_RELEASE_SEQUENCE=4 -DAM1_FIRMWARE_RELEASE_VERSION="r8"' \
  --build-path ../family4 .
python3 tools/flash-test-box.py ../family4 --board 4mb --sequence 4 --version r8
```

The last command checks the specified release identity, application size, partition layout and attached board without writing. Only after review, add `--upload` to upload the checked build (use --board 8mb for the larger Feather). This replaces firmware and boot selection while retaining NVS. Leave the paired FAT32 card installed. On the preceding firmware, sync contacts, save a short recording and leave a draft before the update. Record the Box UUID. Use disposable test data for the separate reset test.

## After updating

1. Repeat the baseline checks. Confirm the same UUID, saved Wi-Fi, pairing and contact names. Play the old recording and draft, record again on the same card, then reboot and verify persistence. Check that serial input cannot operate the controls.
2. Record offline. Reboot with a draft and confirm preview still works. Reconnect and exchange audio both ways. Interrupt a send and retry. Verify one received copy, correct sender, timestamps and alerts.
3. Eject USB and press Done. Check messaging resumes. Verify a signed update on one pilot device, then test a deliberately unconfirmed trial and rollback. Check that a late recording survives and USB export defers reboot until eject.
4. Revoke the test pairing online. Verify that the old archive and USB export are inaccessible after reboot and relinking. Check that the warning leads to Settings > Disk and that canceling the reset preserves the card.
5. On the disposable test archive choose **Settings > Disk > Erase & set up again** and hold Record for three seconds. Check for a new UUID and fresh Wi-Fi and pairing setup. Relink, test recording and USB export, and verify the old files are gone. Check interruption during card erasure prompts before retrying. Remove test registrations from the app.

Stop shipment for a reproducible responsiveness regression, lost or duplicated audio, a reset, failed recovery or exposure of a previous assignment. A failed trial suppresses its sequence and lower sequences. A damaged OTA record pauses installation until serviced.

| Box | Target / public UUID | Responsiveness | Audio and reboot | Clean setup |
| --- | --- | --- | --- | --- |
| 1 | 4 MB PSRAM | Pending | Pending | Pending |
| 2 | Pending | Pending | Pending | Pending |
| 3 | Pending | Pending | Pending | Pending |
| 4 | Pending | Pending | Pending | Pending |
| 5 | Pending | Pending | Pending | Pending |

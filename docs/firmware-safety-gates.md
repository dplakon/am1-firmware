# Firmware safety gates

Every PR and push to main runs native tests, source checks and two family builds. If a gate fails, hold the release. Preserve the working slot, SD card, pairing and NVS. Never use an erase to clear a CI failure.

## Reproduce locally

Use the [Arduino CLI setup](../README.md#build-and-upload-with-arduino-cli), Clang, OpenSSL 3 and cppcheck 2.13. Adjust the library path for your sketchbook.

```sh
python3 tools/firmware_safety.py origin/main
python3 tests/firmware/run-cloud-s3-ux-tests.py --libraries "$HOME/Arduino/libraries"
python3 -m unittest discover -s tests/firmware
bash tools/check-cpp.sh
bash tools/build-safety.sh 4mb_psram
bash tools/build-safety.sh 8mb_nopsram
```

| Failure | First action |
| --- | --- |
| Native or UBSan | Reproduce the first failed assertion. Check the persisted trial record, slot switch count and scripted network replies. The wire tests use synthetic fixtures by default. |
| BRICK01, OTA01, OTA03 | Restore core 3.3.12, the correct FQBN, NVS wrapper and stock boot files. Compare the generated partition binary, slot declarations, bootloader hashes and rollback setting. |
| BRICK02 | Remove the new erase or format. Keep explicit reset and credential cleanup in their reviewed sites. |
| BRICK03 | Restore signature and digest checks, trial persistence, deferred confirmation and rollback. Inspect the affected guard in `tools/firmware_safety.py` and the ELF symbols. Review changed control flow before refreshing any fingerprint. |
| FLAG01, RAM05, OTA04 | Remove the flag, use fixed buffers, or yield between polls. Preserve 15 s idle and 120 s overall HTTP deadlines. New waits need an elapsed-time bound. |
| OTA02 | Inspect the application .bin and map. Trim code or assets. Above 85% of the smaller slot warns, above 90% fails. The standalone release preflight keeps its 85% limit. |
| RAM01–04 or contact stack | Compare ELF sizes with `tests/firmware/memory-test.cpp`. Look for a duplicated workspace, growing array or large local copy. See the capacity exception below. |
| cppcheck | Inspect the reported path and line. Reproduce a crash before changing runtime code. Reviewed diagnostics are visible in the log. |

A deliberate layout change needs **new lines in the same commit** in `docs/firmware-layout-override.md` starting with `Reason:`, `Recovery:` and `Validation:`. Explain compatibility with deployed Boxes, recovery after lost power and evidence for both boards. Update the reviewed artifact digests too. A prior note cannot authorize a later change.

Allocation lint covers the sketch, App*, Device*, Firmware*, WiFi*, LinkScheduler, Message*, Receive*, GroupService, GroupProtocol and files named for network, transport, TLS, HTTP, OTA, updater or check-in work. These are conservative source checks. Review aliases and indirect calls manually.

## Decisions for Lara

**RAM03 is expected to fail at 128 allocated groups on both boards.** Decide how to recover OTA space after measuring both full Boxes. Caps remain unchanged. Run a built `build/<target>/memory-test --require-ota` for a failing exit. The regular suite accepts only the two recorded deficits at the ceilings.

Static RAM is the Arduino CLI `Global variables use` count in bytes. Both measurements used the CI builds in `tools/build-safety.sh` against firmware exported from r14 (`1274586`) with ESP32 core 3.3.12. Each ceiling adds 1,024 bytes to that board’s measurement.

| Board | r14 static | Ceiling (+1 KiB) | OTA shortfall at ceiling |
| --- | ---: | ---: | ---: |
| 4 MB | 168,552 | 169,576 | 1,432 |
| 8 MB | 168,460 | 169,484 | 1,340 |

The 327,680-byte internal budget excludes PSRAM. Static DRAM already includes full contact, message index, history cache, inbox and update workspaces. History rows live on SD. Each eight-group block adds 2,400 bytes. Reserve 16 bytes per allocation, 8 KiB for the loop stack and a provisional 56 KiB for system tasks, radio and drivers. The 1 KiB growth margin still leaves room in aggregate for one 51,200-byte TLS block. OTA adds a 4,096-byte flash sector, 16 withheld bytes and two allocation allowances. Recording and OTA are mutually exclusive.

The system and allocator allowances are planning assumptions. Validate free internal RAM and the largest free block before TLS and during each Range after repeated traffic and recording. Confirm a signed update, a failed trial and power interruption on hardware. Native arithmetic cannot prove heap contiguity or physical recovery.

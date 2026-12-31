#!/usr/bin/env bash
set -euo pipefail
case "${1:-}" in
  4mb_psram) fqbn=esp32:esp32:adafruit_feather_esp32s3:PartitionScheme=min_spiffs,PSRAM=enabled ;;
  8mb_nopsram) fqbn=esp32:esp32:adafruit_feather_esp32s3_nopsram:PartitionScheme=default_8MB ;;
  *) echo "Expected 4mb_psram or 8mb_nopsram" >&2; exit 2 ;;
esac
target=adafruit_feather_esp32s3_$1
out="$PWD/build/$target"
sketch=$(mktemp -d)/am1-firmware
trap 'rm -rf "${sketch%/*}"' EXIT
mkdir -p "$out" "$sketch"
arduino-cli core list | grep -E '^esp32:esp32 +3\.3\.12 '

for source in ./*.{h,hpp,c,cpp,cc,ino,S}; do
  if [[ -f $source ]]; then cp "$source" "$sketch/"; fi
done
for item in src partitions.csv bootloader.bin build_opt.h; do
  if [[ -e $item ]]; then cp -R "$item" "$sketch/"; fi
done
arduino-cli compile --build-property 'compiler.c.elf.extra_flags=-Wl,--wrap=nvs_flash_init' \
  --build-property 'compiler.cpp.extra_flags=-DAM1_FIRMWARE_RELEASE_SEQUENCE=11 -DAM1_FIRMWARE_RELEASE_VERSION="r14"' \
  --fqbn "$fqbn" --build-path "$out" "$sketch" | tee "$out.log"
clang++ -std=c++17 -DARDUINO=10819 -DAM1_FIRMWARE_RELEASE_SEQUENCE=11 '-DAM1_FIRMWARE_RELEASE_VERSION="r14"' -Itests/firmware/app-support -Itests/firmware/cloud-support -Itests/firmware/v2-support tests/firmware/memory-test.cpp -o "$out/memory-test"
"$out/memory-test"
data_dir="$HOME/.arduino15"
if [[ $(uname) == Darwin ]]; then data_dir="$HOME/Library/Arduino15"; fi
tools_dir="${ARDUINO_DIRECTORIES_DATA:-$data_dir}/packages/esp32/tools"
export XTENSA_BIN
XTENSA_BIN=$(dirname "$(find "$tools_dir" -name xtensa-esp32s3-elf-objdump -print -quit)")
python3 tests/firmware/check-contact-stack.py --elf "$out/am1-firmware.ino.elf" --objdump "$XTENSA_BIN/xtensa-esp32s3-elf-objdump"
python3 tools/check_safety.py "$out"

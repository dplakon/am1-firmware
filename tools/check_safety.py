"""Gate the actual linked application and the partition binary shipped with it."""
from hashlib import sha256
import os
import re
import struct
import subprocess
import sys
from pathlib import Path


# Pinned stock 3.3.12 artifacts catch indirect changes through board options.
def verify_layout(out):
    small = out.name.endswith("_4mb_psram")
    expected = {
        "am1-firmware.ino.bootloader.bin": (
            "66cf6c060fc857c8ea6d6812aab8e9b27448431846426218b6fb81526b31e564" if small else
            "883bb1e4765f12902e56b4bb901d0504df2ea2396bba8d79a7b29ae87d4b3658"),
        "am1-firmware.ino.partitions.bin": (
            "0a8b5720e7b77ff11f1462458c3a509dee79224e5279898f26d6a2e3ae0517b7" if small else
            "1d9cca96de0fe07ad7fc0648b9878ddecd9ce565e38b589ad20fea698ed4c80c"),
        "boot_app0.bin": "f94c5d786a7a8fab06ac5d10e33bf37711a6697636dc037559ea19cc410a17f0",
    }
    for path, digest in expected.items():
        if sha256((out / path).read_bytes()).hexdigest() != digest:
            sys.exit(f"BRICK01 {path} changed. Review layout and recovery before updating its digest.")


def smaller_slot(table):
    slots = {}
    for offset in range(0, len(table), 32):
        magic, kind, subtype, start, size = struct.unpack_from("<HBBII", table, offset)
        if magic != 0x50AA:
            break
        if kind == 0 and 16 <= subtype <= 31:
            if subtype in slots or size == 0:
                raise ValueError("OTA01 duplicate or empty OTA slot")
            slots[subtype] = (start, size)
    if slots.keys() != {16, 17} or slots[16][0] + slots[16][1] > slots[17][0]:
        raise ValueError("OTA01 expected disjoint ota_0 and ota_1")
    return min(size for _, size in slots.values())


def check(image, slot, used, budget):
    usage = f"{image}/{slot} ({100 * image / slot:.2f}%), static DRAM {used}/{budget}"
    print(usage, flush=True)
    if image * 100 > slot * 90:
        raise ValueError("OTA02 image exceeds 90% of smaller slot")
    if image * 100 > slot * 85:
        print(f"::warning::OTA02 above 85%: {usage}")
    if used > budget:
        raise ValueError("RAM01 static DRAM exceeds r14 + 1024 bytes")


def main(out):
    verify_layout(out)
    app = out / "am1-firmware.ino.bin"
    slot = smaller_slot((out / "am1-firmware.ino.partitions.bin").read_bytes())
    log = (out.with_suffix(".log")).read_text()
    used, total = re.findall(r"Global variables use (\d+) bytes .*Maximum is (\d+) bytes", log)[0]
    if int(total) != 327680 or "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y" not in (out / "sdkconfig").read_text().splitlines():
        sys.exit("OTA03 unexpected DRAM or rollback disabled")
    limits = subprocess.check_output([out / "memory-test", out.name, used], text=True).splitlines()
    budget = int(limits[0])
    nm = Path(os.environ["XTENSA_BIN"]) / "xtensa-esp32s3-elf-nm"
    symbols = subprocess.check_output([nm, "-S", "--radix=d", out / "am1-firmware.ino.elf"], text=True)
    for function in ("verifyRollbackLater", "__wrap_nvs_flash_init", "mbedtls_ecdsa_verify",
                     "esp_ota_mark_app_valid_cancel_rollback", "esp_ota_mark_app_invalid_rollback_and_reboot"):
        if not re.search(rf" T {function}$", symbols, re.M):
            sys.exit(f"BRICK03 missing strong symbol {function}")
    sizes = {name: int(size) for size, name in re.findall(r"^\d+ +(\d+) [BD] (\w+)$", symbols, re.M)}
    for line in limits[1:]:
        name, limit = line.split()
        if name not in sizes or sizes[name] > int(limit):
            sys.exit(f"RAM04 {name}: linked {sizes.get(name)} bytes, budget {limit}")
    check(app.stat().st_size, slot, int(used), budget)
    subprocess.run([sys.executable, "tools/check-firmware-size.py", app, out.name,
                    "--sequence", "11", "--version", "r14", "--ci-slot", str(slot)], check=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]))

"""Validate a stamped family build and optionally upload it to one Feather."""
from pathlib import Path
import argparse
import json
import shutil
import struct
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
board = "esp32:esp32:adafruit_feather_esp32s3"
target = "adafruit_feather_esp32s3_4mb_psram"
fqbn = board + ":PartitionScheme=min_spiffs,PSRAM=enabled"
cli = shutil.which("arduino-cli") or "/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path, help="Arduino CLI family build directory")
parser.add_argument("--version", required=True)
parser.add_argument("--sequence", required=True, type=int)
parser.add_argument("--board", choices=("4mb", "8mb"), default="4mb")
parser.add_argument("--port", help="require this specific USB port")
parser.add_argument("--upload", action="store_true", help="write family firmware to the verified board")
args = parser.parse_args()
slot = 0x1e0000
if args.board == "8mb":
    board += "_nopsram"
    target = "adafruit_feather_esp32s3_8mb_nopsram"
    fqbn = board + ":PartitionScheme=default_8MB"
    slot = 0x330000
directory = args.build.resolve()
image = directory / "am1-firmware.ino.bin"
subprocess.run([sys.executable, str(root / "tools/check-firmware-size.py"), str(image), target,
                "--version=" + args.version, "--sequence", str(args.sequence)], check=True)
for suffix in ("bootloader.bin", "partitions.bin"):
    if not (directory / ("am1-firmware.ino." + suffix)).is_file():
        sys.exit("Missing " + suffix)
table = (directory / "am1-firmware.ino.partitions.bin").read_bytes()
required = [(1, 2, 0x9000, 0x5000), (1, 0, 0xe000, 0x2000),
            (0, 16, 0x10000, slot), (0, 17, 0x10000 + slot, slot)]
for i, entry in enumerate(required):
    if len(table) < (i+1)*32 or struct.unpack_from("<HBBII", table, i*32) != (0x50aa, *entry):
        sys.exit(f"Expected the {args.board} dual-slot partition layout")
ports = json.loads(subprocess.check_output([cli, "board", "list", "--format", "json"]))["detected_ports"]
matches = [p["port"]["address"] for p in ports
           if [b["fqbn"] for b in p.get("matching_boards", [])] == [board]
           and (not args.port or args.port == p["port"]["address"])]
if len(matches) != 1:
    sys.exit("Expected one matching Feather ESP32-S3. Check the cable and --port.")
print(f"{target} family target on {matches[0]}. Credentials are stored in plaintext.", flush=True)
if args.upload:
    subprocess.run([cli, "upload", "--fqbn", fqbn, "--port", matches[0],
                    "--input-dir", str(directory), str(root)], check=True)
else:
    print("Preflight only. No device writes.")

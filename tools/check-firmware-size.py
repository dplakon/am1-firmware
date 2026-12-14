#!/usr/bin/env python3
"""Check an Arduino application .bin against 85% of its AM-1 OTA slot."""
import argparse
from pathlib import Path
import re
import sys


def application_slots():
    header = Path(__file__).resolve().parents[1] / "FirmwareRelease.h"
    pairs = re.findall(r"^\s*AM1_APPLICATION_SLOT\(\s*(\w+)\s*,\s*(\d+)\s*\)",
                       header.read_text(), re.MULTILINE)
    return {target: int(slot_bytes) for target, slot_bytes in pairs}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="the sketch .ino.bin")
    parser.add_argument("target", help="the firmware release target")
    args = parser.parse_args()
    slot_bytes = application_slots().get(args.target)
    if slot_bytes is None:
        sys.exit(f"Unknown firmware target: {args.target}")
    if not args.image.is_file():
        sys.exit(f"Application image is not a file: {args.image}")
    image_bytes = args.image.stat().st_size
    limit_bytes = slot_bytes * 85 // 100
    usage = f"{args.target}: {image_bytes} bytes of {slot_bytes} slot bytes ({image_bytes * 100 / slot_bytes:.2f}%)"
    if image_bytes > limit_bytes:
        sys.exit(f"{usage} exceeds the 85% limit of {limit_bytes} bytes")
    print(usage)


if __name__ == "__main__":
    main()

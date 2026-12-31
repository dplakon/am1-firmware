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
    parser.add_argument("--version", default="r6", help="expected firmware version (default r6)")
    parser.add_argument("--sequence", type=int, default=1, help="expected release sequence (default 1)")
    parser.add_argument("--test-only", action="store_true", help="require the non-shipping test profile")
    parser.add_argument("--ci-slot", type=int, help="cross-check compiled partition bytes and apply CI 90%% limit")
    args = parser.parse_args()
    slot_bytes = application_slots().get(args.target)
    if slot_bytes is None:
        sys.exit(f"Unknown firmware target: {args.target}")
    if not args.image.is_file():
        sys.exit(f"Application image is not a file: {args.image}")
    image_bytes = args.image.stat().st_size
    if args.ci_slot is not None and args.ci_slot != slot_bytes:
        sys.exit("OTA01 partition and firmware slot sizes disagree")
    percent = 90 if args.ci_slot is not None else 85
    limit_bytes = slot_bytes * percent // 100
    usage = f"{args.target}: {image_bytes} bytes of {slot_bytes} slot bytes ({image_bytes * 100 / slot_bytes:.2f}%)"
    if image_bytes > limit_bytes:
        sys.exit(f"{usage} exceeds the {percent}% limit of {limit_bytes} bytes")
    image = args.image.read_bytes()
    if not image.startswith(b"\xe9"):
        sys.exit("Expected a nonempty ESP application image")
    stamps = re.findall(rb"AM1-IMAGE-v1\|([a-z0-9_]+)\|([0-9A-Za-z._-]{1,32})\|([1-9][0-9]{0,9})\x00", image)
    expected = (args.target.encode(), args.version.encode(), str(args.sequence).encode())
    if stamps != [expected] or not 1 <= args.sequence <= 2147483647:
        sys.exit(f"Missing, ambiguous or mismatched firmware identity. Expected {args.target} {args.version} sequence {args.sequence}")
    profile = b"test-only" if args.test_only else b"family"
    if re.findall(rb"AM1-PROFILE-v1\|([a-z-]+)\x00", image) != [profile]:
        sys.exit(f"Missing or wrong build profile. Expected {profile.decode()}")
    print(f"{usage}, version {args.version}, sequence {args.sequence}")


if __name__ == "__main__":
    main()

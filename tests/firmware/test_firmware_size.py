from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class FirmwareSizeTest(unittest.TestCase):
    def check_image(self, image_bytes, target="adafruit_feather_esp32s3_4mb_psram", *options, stamp=None, profile=b"family"):
        script = Path(__file__).resolve().parents[2] / "tools/check-firmware-size.py"
        with tempfile.TemporaryDirectory() as directory:
            image = Path(directory) / "am1-firmware.ino.bin"
            with image.open("wb") as output:
                output.write(b"\xe9" + (stamp if stamp is not None else f"AM1-IMAGE-v1|{target}|r6|1\0".encode()))
                output.write(b"AM1-PROFILE-v1|" + profile + b"\0")
                output.truncate(image_bytes)
            return subprocess.run([sys.executable, script, image, target, *options], capture_output=True, text=True)

    def test_release_flags_required(self):
        root = Path(__file__).resolve().parents[2]
        sequence = "-DAM1_FIRMWARE_RELEASE_SEQUENCE=4"
        version = '-DAM1_FIRMWARE_RELEASE_VERSION="r8"'
        for flags in ([], [sequence], [version]):
            result = subprocess.run(
                ["clang++", "-std=c++17", "-x", "c++", "-fsyntax-only", *flags, "-"],
                cwd=root, input='#include "FirmwareRelease.h"\n', capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("-DAM1_FIRMWARE_RELEASE_SEQUENCE", result.stderr)
            self.assertIn("-DAM1_FIRMWARE_RELEASE_VERSION", result.stderr)

    def test_pass(self):
        result = self.check_image(1_671_168, "adafruit_feather_esp32s3_8mb_nopsram")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("1671168 bytes of 3342336 slot bytes (50.00%)", result.stdout)

    def test_exactly_at_limit(self):
        result = self.check_image(1_671_168)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("85.00%", result.stdout)

    def test_over_limit(self):
        result = self.check_image(1_671_169)
        self.assertEqual(result.returncode, 1)
        self.assertIn("exceeds the 85% limit of 1671168 bytes", result.stderr)

    def test_empty_or_unstamped(self):
        self.assertNotEqual(self.check_image(0).returncode, 0)
        self.assertNotEqual(self.check_image(512, stamp=b"").returncode, 0)

    def test_identity(self):
        target = "adafruit_feather_esp32s3_8mb_nopsram"
        stamp = f"AM1-IMAGE-v1|{target}|r6.1|2\0".encode()
        options = ("--version", "r6.1", "--sequence", "2")
        self.assertEqual(self.check_image(512, target, *options, stamp=stamp).returncode, 0)
        for board, flags, data in [
            ("adafruit_feather_esp32s3_4mb_psram", options, stamp),
            (target, options[:2], stamp), (target, options[2:], stamp), (target, options, stamp * 2)
        ]:
            self.assertIn("mismatched", self.check_image(512, board, *flags, stamp=data).stderr)

    def test_test_image_is_never_a_release(self):
        self.assertIn("wrong build profile", self.check_image(512, profile=b"test-only").stderr)
        target = "adafruit_feather_esp32s3_4mb_psram"
        self.assertEqual(self.check_image(512, target, "--test-only", profile=b"test-only").returncode, 0)
        self.assertNotEqual(self.check_image(512, target, "--test-only").returncode, 0)

    def test_unknown_target(self):
        result = self.check_image(100, "unknown")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Unknown firmware target", result.stderr)


if __name__ == "__main__":
    unittest.main()

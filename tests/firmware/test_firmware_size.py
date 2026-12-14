from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class FirmwareSizeTest(unittest.TestCase):
    def check_image(self, image_bytes, target="adafruit_feather_esp32s3_4mb_psram"):
        script = Path(__file__).resolve().parents[2] / "tools/check-firmware-size.py"
        with tempfile.TemporaryDirectory() as directory:
            image = Path(directory) / "am1-firmware.ino.bin"
            with image.open("wb") as output:
                output.truncate(image_bytes)
            return subprocess.run([sys.executable, script, image, target], capture_output=True, text=True)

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

    def test_unknown_target(self):
        result = self.check_image(100, "unknown")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Unknown firmware target", result.stderr)


if __name__ == "__main__":
    unittest.main()

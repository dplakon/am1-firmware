from contextlib import redirect_stdout
import io
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tools'))
import firmware_safety as lint
import check_safety as gate


class ReleaseTests(unittest.TestCase):
    def test_smaller_slot_and_bad_table(self):
        def slot(index, start, length):
            return struct.pack('<HBBII20x', 0x50AA, 0, 16+index, start, length)
        first = slot(0, 100, 200)
        second = slot(1, 300, 100)
        self.assertEqual(gate.smaller_slot(first+second), 100)
        self.assertEqual(gate.smaller_slot(slot(0, 100, 50)+second), 50)
        for corrupt in (b'', first, first+first, first+slot(1, 200, 100)):
            with self.assertRaisesRegex(ValueError, 'OTA01'):
                gate.smaller_slot(corrupt)

    def test_exact_thresholds(self):
        for size in (850, 851, 900):
            with redirect_stdout(io.StringIO()) as log:
                gate.check(size, 1000, 42, 42)
            self.assertEqual('::warning::' in log.getvalue(), size > 850)
        with redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(ValueError, 'OTA02'):
                gate.check(901, 1000, 0, 42)
            with self.assertRaisesRegex(ValueError, 'RAM01'):
                gate.check(1, 1000, 43, 42)

    def test_budget_matches_firmware(self):
        # Private arrays and stack buffers cannot be sized via host sizeof.
        for path, patterns in {
            'GroupHistory.h': ['sizeof(Slot)==300', 'blockSize=8;', 'Slot[blockSize]'],
            'Catalog.h': ['Cachecache[4]', 'nextCache++%4'],
            'FirmwareHttp.h': ['charheader[2048]', 'uint8_tblock[1024]'],
            'AppHTTP.h': ['request[1024]', 'headers[2048]', 'chunk[512]'],
            'MessageReceiver.h': ['request[512]', 'wav[44]'],
        }.items():
            for pattern in patterns:
                self.assertIn(pattern, lint.compact(lint.code((root/path).read_text())), path)


class SourceTests(unittest.TestCase):
    def reject(self, path, addition, expected):
        source = (root/path).read_text() if (root/path).exists() else ''
        errors = list(lint.violations(path, source, source+'\n'+addition))
        self.assertIn(expected, [error.split()[0] for error in errors], addition)

    def test_new_sites(self):
        for call in ['esp_flash_erase_region(f,0,1)', 'SD.format()', 'f_mkfs(p)',
                     'nvs_flash_erase()', 'nvs_erase_all(n)', 'ESP.flashEraseSector(0)',
                     'Preferences storage; storage.clear()', 'esp_partition_erase_range (p,0,1)']:
            self.reject('ResetCard.cpp', call, 'BRICK02')
        for item in ['#ifdef NEW_BEHAVIOR', 'constexpr bool fast = true;', 'featureFlagEnabled()']:
            self.reject('New.h', item, 'FLAG01')
        for item in ['String s;', 'new Widget', 'malloc(100)']:
            self.reject('DeviceTransport.h', item, 'RAM05')
        for item in ['while(true){}', 'for (;;) {}', 'do { work(); } while(ready);']:
            self.reject('FirmwareHttp.h', item, 'OTA04')
        self.assertFalse(list(lint.violations('FirmwareExtra.h', '',
            '/* while (true) {} */ while(millis()-start < limit){ poll(); }')))

    def test_control_flow(self):
        for path, token in [('FirmwareRollback.cpp', 'return true;'),
                            ('FirmwareTrialRuntime.h', 'confirm(now);'),
                            ('FirmwareTrialRuntime.h', 'esp_ota_mark_app_invalid_rollback_and_reboot()'),
                            ('FirmwareUpdater.h', 'manifestValidationError()'),
                            ('FirmwareCryptoMbedTls.cpp', 'mbedtls_ecdsa_verify'),
                            ('am1-firmware.ino', 'firmwareUpdater.service(')]:
            source = (root/path).read_text()
            for replacement in ['/* '+token+' */', 'if(false) '+token]:
                modified = source.replace(token, replacement)
                self.assertTrue(any(e.startswith('BRICK03') for e in lint.violations(path, source, modified)), token)

    def test_layout_override_must_be_new_and_documented(self):
        self.assertTrue(lint.layout_change('FirmwareRelease.h', '+AM1_APPLICATION_SLOT(box, 10)', False))
        self.assertTrue(lint.layout_change('bootloader.bin', '', True))
        for note, rejected in [('', True), ('+Reason: because', True),
                               ('+Reason: real reason\n+Recovery: boot previous slot\n+Validation: both boards', False)]:
            with patch.object(lint, 'git', side_effect=['partitions.csv\n', '', '', note]):
                self.assertEqual(bool(list(lint.layout_errors('parent', 'commit'))), rejected)

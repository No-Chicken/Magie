"""Offline fixtures for bidirectional 3/3.5 MiB OTA layout migration."""
import hashlib
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

TOOL = Path(__file__).resolve().parents[1] / 'ota_layout_migration.py'
spec = importlib.util.spec_from_file_location('ota_layout_migration', TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


def table(layout):
    raw = b''.join(struct.pack('<HBBII16sI', 0x50aa, t, s, o, n, name.encode(), 0)
                   for name, t, s, o, n in layout)
    return (raw + b'\xeb\xeb' + b'\xff' * 14 + hashlib.md5(raw).digest()).ljust(4096, b'\xff')


def directory(records, generation=3):
    raw = bytearray(b'\xff' * 4096)
    struct.pack_into('<8sIIQ8s', raw, 0, b'TRDIR001', 1, len(records), generation, bytes(8))
    for i, (name, offset, body) in enumerate(records):
        struct.pack_into('<32sIII32sI', raw, 32 + 80 * i, name.encode(), 1, offset,
                         len(body), hashlib.sha256(body).digest(), 0)
    struct.pack_into('<II', raw, 4088, zlib.crc32(raw[:4088]), 0)
    return raw


def fixture(layout=None, package_offset=0x2000):
    layout = tool.OLD_LAYOUT if layout is None else layout
    b = bytearray(b'\xff' * tool.FLASH_SIZE)
    b[0x8000:0x9000] = table(layout)
    rows = {r[0]: r for r in layout}
    ab = rows['storage'][3]
    header = bytearray(1024)
    struct.pack_into('<4sHHI', header, 0, b'EEAS', 1, 1, 0)
    bank = bytearray(128)
    struct.pack_into('<4s6HI', bank, 0, b'EEGF', 2, 2, 1, 1, 1, 2, 2)
    struct.pack_into('<HII', bank, 20, 100, 0, 2)
    bank[64:66] = b'xy'
    struct.pack_into('<IIBB48sH', header, 12, 1024, len(bank), 1, 0, b'picture', 0)
    b[ab:ab + 1024] = header
    b[ab + 1024:ab + 1152] = bank
    pb = rows['app_packages'][3]
    body = b'TRPKG001' + b'payload' * 64
    b[pb + package_offset:pb + package_offset + len(body)] = body
    b[pb:pb + 4096] = directory([('demo.app', package_offset, body)])
    return b


class MigrationTests(unittest.TestCase):
    def test_bidirectional_export_preserves_source_and_pads_expanded_tail(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            for source_layout, target_name, target_layout in (
                    (tool.OLD_LAYOUT, '3.5-mib', tool.NEW_LAYOUT),
                    (tool.NEW_LAYOUT, '3-mib', tool.OLD_LAYOUT)):
                b = fixture(source_layout)
                b[0xff0000:0xff0010] = b'private-app-data'
                source = root / (target_name + '-backup.bin'); source.write_bytes(b)
                pt = root / (target_name + '-table.bin'); pt.write_bytes(table(target_layout)[:3072])
                target = root / target_name
                report = tool.export_backup(source, target, pt, target_layout=target_name)
                source_rows = {r[0]: r for r in source_layout}
                target_rows = {r[0]: r for r in target_layout}
                self.assertEqual(report['target_layout'], target_name)
                for label, filename in (('storage', 'storage.bin'), ('app_packages', 'app_packages.bin')):
                    address, source_size = source_rows[label][3:5]
                    target_size = target_rows[label][4]
                    expected = bytes(b[address:address + min(source_size, target_size)])
                    expected += b'\xff' * max(0, target_size - source_size)
                    exported = (target / filename).read_bytes()
                    self.assertEqual(exported, expected)
                    entry = next(e for e in report['exports'] if e['file'] == filename)
                    self.assertEqual(entry['destination_address'], target_rows[label][3])
                    self.assertEqual(entry['sha256'], hashlib.sha256(expected).hexdigest())

    def test_target_table_mismatch_and_referenced_truncation_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td); source = root / 'backup.bin'; pt = root / 'table.bin'
            source.write_bytes(fixture(tool.NEW_LAYOUT)); pt.write_bytes(table(tool.NEW_LAYOUT))
            target = root / 'rejected'
            with self.assertRaisesRegex(ValueError, 'destination'):
                tool.export_backup(source, target, pt, target_layout='3-mib')
            self.assertFalse(target.exists())
            source.write_bytes(fixture(package_offset=0x3e0000)); pt.write_bytes(table(tool.NEW_LAYOUT))
            with self.assertRaisesRegex(ValueError, 'capacity'):
                tool.export_backup(source, target, pt, target_layout='3.5-mib')
            self.assertFalse(target.exists())

    def test_count_zero_asset_directory_has_no_referenced_extents(self):
        b = fixture()
        struct.pack_into('<H', b, 0x610006, 0)
        # Deletion leaves old banks/padding unreferenced; they must not be counted.
        report = tool.inspect_backup(b)
        self.assertEqual(report['assets']['count'], 0)
        self.assertEqual(report['assets']['referenced_bytes'], 0)
        self.assertEqual(report['assets']['high_watermark'], 1024)
        self.assertEqual(report['assets']['entries'], [])
        self.assertIn('rejects count=0', report['assets']['runtime_note'])

    def test_real_last_asset_deletion_erases_header_only(self):
        b = fixture()
        stale = b'unreferenced-old!'
        b[0x611000:0x611000 + len(stale)] = stale
        b[0x610000:0x611000] = b'\xff' * 4096
        report = tool.inspect_backup(b)
        self.assertEqual(report['assets']['count'], 0)
        self.assertEqual(report['assets']['high_watermark'], 1024)
        self.assertEqual(report['assets']['referenced_bytes'], 0)

    def test_old_and_new_layout_md5_and_data_checks(self):
        for layout in (tool.OLD_LAYOUT, tool.NEW_LAYOUT):
            report = tool.inspect_backup(fixture(layout))
            self.assertEqual(report['assets']['count'], 1)
            self.assertEqual(report['packages']['count'], 1)
            self.assertEqual(report['packages']['high_watermark'], 0x3000)
            self.assertEqual(report['packages']['selected_sector'], 0)

    def test_bad_partition_md5_and_wrong_exact_layout(self):
        b = fixture(); b[0x8008] ^= 1
        with self.assertRaisesRegex(ValueError, 'MD5'): tool.inspect_backup(b)
        bad = list(tool.OLD_LAYOUT); bad[5] = ('storage', 1, 0x82, 0x620000, 0x500000)
        b[0x8000:0x9000] = table(bad)
        with self.assertRaisesRegex(ValueError, 'layout'): tool.inspect_backup(b)

    def test_destination_table_accepts_idf_size_and_rejects_old_table(self):
        self.assertEqual(tool.inspect_partition_table(table(tool.NEW_LAYOUT)[:3072]), tool.NEW_LAYOUT)
        b = bytearray(table(tool.NEW_LAYOUT)); b[0xfff] = 0
        with self.assertRaisesRegex(ValueError, 'trailing'): tool.inspect_partition_table(b)

    def test_asset_extent_and_frame_bounds_rejected(self):
        for field, value in ((12, 0x500000), (16, 0xffffffff)):
            b = fixture(); struct.pack_into('<I', b, 0x610000 + field, value)
            with self.assertRaisesRegex(ValueError, 'asset'): tool.inspect_backup(b)
        b = fixture(); struct.pack_into('<I', b, 0x610400 + 26, 200)
        with self.assertRaisesRegex(ValueError, 'frame'): tool.inspect_backup(b)

    def test_valid_source_extent_beyond_new_capacity_rejected(self):
        b = fixture(package_offset=0x3e0000)
        with self.assertRaisesRegex(ValueError, 'capacity'): tool.inspect_backup(b)
        # Even an older valid page must fit: retaining it permits runtime fallback.
        body = b'TRPKG001' + b'old'
        b = fixture(); b[0xef0000:0xef0000 + len(body)] = body
        b[0xb11000:0xb12000] = directory([('demo.old', 0x3e0000, body)], 2)
        with self.assertRaisesRegex(ValueError, 'capacity'): tool.inspect_backup(b)

    def test_package_hash_mismatch_rejected(self):
        b = fixture(); b[0xb12010] ^= 1
        with self.assertRaisesRegex(ValueError, 'SHA-256'): tool.inspect_backup(b)

    def test_invalid_directory_page_falls_back_like_runtime(self):
        b = fixture(); b[0xb11000:0xb12000] = directory([], 4)
        b[0xb11ff8] ^= 1
        report = tool.inspect_backup(b)
        self.assertEqual(report['packages']['selected_sector'], 0)
        self.assertEqual(report['packages']['valid_sectors'], [0])
        b[0xb11ff8] ^= 1
        report = tool.inspect_backup(b)
        self.assertEqual(report['packages']['selected_sector'], 1)
        self.assertEqual(report['packages']['count'], 0)
        # CRC-valid but structurally invalid records are also ignored by runtime.
        raw = directory([('demo.invalid', 0x500000, b'TRPKG001')], 5)
        b[0xb11000:0xb12000] = raw
        self.assertEqual(tool.inspect_backup(b)['packages']['selected_sector'], 0)

    def test_same_generation_conflict_and_unknown_committed_family(self):
        b = fixture(); b[0xb11000:0xb12000] = directory([], 3)
        with self.assertRaisesRegex(ValueError, 'conflict'): tool.inspect_backup(b)
        raw = directory([], 4); raw[:8] = b'TRDIR002'
        struct.pack_into('<I', raw, 4088, zlib.crc32(raw[:4088]))
        b[0xb11000:0xb12000] = raw
        with self.assertRaisesRegex(ValueError, 'unsupported'): tool.inspect_backup(b)

    def test_unrecognized_nonblank_store_rejected(self):
        b = fixture(); b[0xb10000:0xb12000] = b'\xff' * 8192
        with self.assertRaisesRegex(ValueError, 'unrecognized'): tool.inspect_backup(b)
        b[0xb10000:0xff0000] = b'\xff' * 0x4e0000
        self.assertEqual(tool.inspect_backup(b)['packages']['count'], 0)

    def test_export_preserves_bytes_excludes_nvs_and_refuses_overwrite(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td); source = root / 'backup.bin'; target = root / 'export'
            b = fixture(); b[0x9000:0x9010] = b'private-nvs-data'; b[0xff0000:0xff0010] = b'private-app-data'
            source.write_bytes(b)
            report = tool.export_backup(source, target)
            self.assertEqual((target / 'storage.bin').read_bytes(), b[0x610000:0xb10000])
            self.assertEqual((target / 'app_packages.bin').read_bytes(), b[0xb10000:0xef0000])
            self.assertEqual({p.name for p in target.iterdir()}, {'storage.bin', 'app_packages.bin', 'report.json'})
            self.assertTrue(report['sensitive_exports'])
            report_text = (target / 'report.json').read_text(encoding='utf-8')
            self.assertNotIn('private-nvs-data', report_text)
            self.assertNotIn('private-app-data', report_text)
            with self.assertRaises(FileExistsError): tool.export_backup(source, target)
            bad = fixture(package_offset=0x3e0000); source.write_bytes(bad)
            rejected = root / 'rejected'
            with self.assertRaises(ValueError): tool.export_backup(source, rejected)
            self.assertFalse(rejected.exists())
            source.write_bytes(fixture())
            pt = root / 'partition-table.bin'; pt.write_bytes(table(tool.OLD_LAYOUT)[:3072])
            with self.assertRaisesRegex(ValueError, 'destination'):
                tool.export_backup(source, rejected, pt)
            self.assertFalse(rejected.exists())
            pt.write_bytes(table(tool.NEW_LAYOUT)[:3072])
            tool.export_backup(source, rejected, pt)
            self.assertEqual((rejected / 'storage.bin').stat().st_size, 0x500000)


if __name__ == '__main__': unittest.main()

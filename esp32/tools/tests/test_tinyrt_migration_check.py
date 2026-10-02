"""Offline migration fixtures; no serial, BLE, device or private keys."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

TOOL = Path(__file__).resolve().parents[1] / "tinyrt_migration_check.py"


def partition_table(storage_size=0x900000):
    entries = [
        (1, 2, 0x9000, 0x4000, b"nvs"),
        (1, 0, 0xD000, 0x2000, b"otadata"),
        (1, 1, 0xF000, 0x1000, b"phy_init"),
        (0, 0x10, 0x10000, 0x300000, b"ota_0"),
        (0, 0x11, 0x310000, 0x300000, b"ota_1"),
        (1, 0x82, 0x610000, storage_size, b"storage"),
    ]
    raw = b"".join(struct.pack("<HBBII16sI", 0x50AA, t, s, o, n, label, 0)
                   for t, s, o, n, label in entries)
    digest = b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(raw).digest()
    return (raw + digest).ljust(4096, b"\xff")


def backup(assets=()):
    data = bytearray(b"\xff" * 0x1000000)
    data[0x8000:0x9000] = partition_table()
    if assets:
        table = bytearray(1024)
        struct.pack_into("<4sHHI", table, 0, b"EEAS", 1, len(assets), 0)
        for index, (offset, size) in enumerate(assets):
            struct.pack_into("<IIBB48sH", table, 12 + 60 * index,
                             offset, size, 1, 0, b"wallpaper", 0)
        data[0x610000:0x610400] = table
    return data


def package(app_id="demo.counter", version=1):
    payload = b"\0asm\1\0\0\0\0\x01\0"
    head = bytearray(256)
    struct.pack_into("<8sHH11I", head, 0, b"TRPKG001", 1, 256,
                     256 + len(payload), 256, len(payload), 256 + len(payload),
                     0, version, 1, 7, 2, 1000, 1)
    head[56:56 + len(app_id)] = app_id.encode("ascii")
    head[88:95] = b"Counter"
    head[152:184] = hashlib.sha256(payload).digest()
    # Structurally plausible but deliberately NOT authenticated. Inspector must
    # never claim cryptographic verification or execute this Wasm fixture.
    head[223] = head[255] = 1
    return bytes(head) + payload


def directory(records=(), generation=1):
    raw = bytearray(b"\xff" * 4096)
    struct.pack_into("<8sIIQ8s", raw, 0, b"TRDIR001", 1, len(records), generation, b"\0" * 8)
    for index, (app_id, version, slot, blob) in enumerate(records):
        struct.pack_into("<32sIII32sI", raw, 32 + index * 80,
                         app_id.encode("ascii"), version, slot, len(blob),
                         hashlib.sha256(blob).digest(), 0)
    struct.pack_into("<II", raw, 4088, zlib.crc32(raw[:4088]), 0)
    return raw


def add_packages(data, records, generation=1, sector=0):
    start = 0xF10000 + sector * 4096
    data[start:start + 4096] = directory(records, generation)
    for _, _, slot, blob in records:
        offset = 0xF12000 + slot * 0x4A000
        data[offset:offset + len(blob)] = blob


class MigrationTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(TOOL.is_file(), "offline migration checker is missing")
        spec = importlib.util.spec_from_file_location("migration_check", TOOL)
        self.tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.tool)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name) / "flash.bin"

    def inspect(self, data, **kwargs):
        self.path.write_bytes(data)
        original = hashlib.sha256(data).digest()
        result = self.tool.inspect_backup(self.path, **kwargs)
        self.assertEqual(hashlib.sha256(self.path.read_bytes()).digest(), original)
        return result

    def test_blank_old_device_needs_no_asset_rewrite(self):
        report = self.inspect(backup())
        self.assertTrue(report["assets"]["fits_5_mib"])
        self.assertEqual(report["assets"]["count"], 0)
        self.assertEqual(report["old_packages"]["count"], 0)
        self.assertTrue(report["new_package_region_erased"])
        self.assertFalse(report["device_access"])

    def test_boundary_uses_highest_end_not_sum_of_lengths(self):
        report = self.inspect(backup([(0x4FF000, 4096)]))
        self.assertTrue(report["assets"]["fits_5_mib"])
        self.assertEqual(report["assets"]["highest_end"], 0x500000)
        report = self.inspect(backup([(0x500000, 64)]))
        self.assertFalse(report["assets"]["fits_5_mib"])
        self.assertEqual(report["assets"]["highest_end"], 0x500040)

    def test_asset_one_byte_over_boundary_is_reported_unsafe(self):
        report = self.inspect(backup([(0x4FF000, 4097)]))
        self.assertFalse(report["assets"]["fits_5_mib"])
        self.assertEqual(report["assets"]["outside_new_partition"], [0])

    def test_bad_asset_ranges_and_overlaps_are_rejected(self):
        for ranges in [[(1000, 20)], [(4096, 0)], [(0x900000, 1)],
                       [(4096, 4097), (8192, 100)]]:
            with self.subTest(ranges=ranges), self.assertRaises(ValueError):
                self.inspect(backup(ranges))

    def test_asset_bad_version_count_flags_and_unknown_magic_are_rejected(self):
        for offset, value in [(4, b"\x02\0"), (6, b"\x11\0"),
                              (21, b"\x01"), (0, b"NOPE")]:
            data = backup([(4096, 100)])
            data[0x610000 + offset:0x610000 + offset + len(value)] = value
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                self.inspect(data)

    def test_dirty_erased_asset_header_is_not_claimed_empty(self):
        data = backup()
        data[0x610020] = 0
        with self.assertRaises(ValueError):
            self.inspect(data)

    def test_wrong_backup_length_and_partition_integrity_are_rejected(self):
        for mutation in ("short", "magic", "md5", "trailing", "unknown-layout"):
            data = backup()
            if mutation == "short": data = data[:-1]
            elif mutation == "magic": data[0x8000] = 0
            elif mutation == "md5": data[0x80D0] ^= 1
            elif mutation == "trailing": data[0x80E0] = 0
            else: data[0x8000:0x9000] = partition_table(0x500000)
            with self.subTest(mutation=mutation), self.assertRaises(ValueError):
                self.inspect(data)

    def test_new_region_dirty_is_reported_without_automatic_erasure(self):
        data = backup()
        data[0xB10000] = 0
        report = self.inspect(data)
        self.assertFalse(report["new_package_region_erased"])
        self.assertEqual(report["old_packages"]["count"], 0)

    def test_explicit_original_app_partitions_are_accepted(self):
        data = backup()
        rows = data[0x8000:0x80C0]
        rows += struct.pack("<HBBII16sI", 0x50AA, 1, 6, 0xF10000, 0xE0000, b"app_packages", 0)
        rows += struct.pack("<HBBII16sI", 0x50AA, 1, 2, 0xFF0000, 0x10000, b"app_data", 0)
        marker = b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(rows).digest()
        data[0x8000:0x9000] = (rows + marker).ljust(4096, b"\xff")
        self.assertEqual(len(self.inspect(data)["partitions"]), 8)

    def test_exports_selected_generation_exact_bytes_without_signature_claim(self):
        data = backup()
        old = package(version=1)
        new = package(version=2)
        add_packages(data, [("demo.counter", 1, 0, old)], 7, 0)
        add_packages(data, [("demo.counter", 2, 1, new)], 8, 1)
        dest = Path(self.tmp.name) / "packages"
        report = self.inspect(data, export_dir=dest)
        self.assertEqual(report["old_packages"]["generation"], 8)
        self.assertEqual(report["old_packages"]["count"], 1)
        item = report["old_packages"]["packages"][0]
        self.assertFalse(item["signature_verified"])
        self.assertEqual(item["sha256"], hashlib.sha256(new).hexdigest())
        self.assertEqual((dest / item["export_file"]).read_bytes(), new)
        self.assertEqual(len(list(dest.iterdir())), 1)

    def test_equal_generation_different_contents_is_rejected(self):
        data = backup()
        add_packages(data, [("demo.counter", 1, 0, package())], 7, 0)
        add_packages(data, [], 7, 1)
        with self.assertRaisesRegex(ValueError, "generation"):
            self.inspect(data)

    def test_two_packages_with_special_ids_export_to_safe_digest_filenames(self):
        data = backup()
        first, second = package("con"), package("..")
        add_packages(data, [("con", 1, 0, first), ("..", 1, 2, second)])
        dest = Path(self.tmp.name) / "packages"
        report = self.inspect(data, export_dir=dest)
        self.assertEqual(report["old_packages"]["count"], 2)
        for item, original in zip(report["old_packages"]["packages"], [first, second]):
            name = item["export_file"]
            self.assertRegex(name, r"^app-[0-9a-f]{64}\.trpkg$")
            self.assertEqual((dest / name).read_bytes(), original)

    def test_corrupt_inactive_directory_requires_manual_recovery(self):
        data = backup()
        add_packages(data, [("demo.counter", 1, 0, package())], 7, 0)
        add_packages(data, [], 6, 1)
        data[0xF11020] = 0
        with self.assertRaisesRegex(ValueError, "CRC"):
            self.inspect(data)

    def test_package_digest_mismatch_prevents_any_exports(self):
        data = backup()
        blob = package()
        add_packages(data, [("demo.counter", 1, 0, blob)])
        data[0xF12000 + 260] ^= 1
        dest = Path(self.tmp.name) / "packages"
        with self.assertRaises(ValueError):
            self.inspect(data, export_dir=dest)
        self.assertFalse(dest.exists())

    def test_second_bad_package_also_prevents_first_package_export(self):
        data = backup()
        add_packages(data, [("demo.one", 1, 0, package("demo.one")),
                            ("demo.two", 1, 1, package("demo.two"))])
        data[0xF5C000 + 260] ^= 1
        dest = Path(self.tmp.name) / "packages"
        with self.assertRaises(ValueError):
            self.inspect(data, export_dir=dest)
        self.assertFalse(dest.exists())

    def test_invalid_old_directory_never_silently_drops_packages(self):
        for mutation in ("crc", "slot", "duplicate", "unsafe-id", "unknown", "dirty-empty"):
            data = backup()
            blob = package()
            records = [("demo.counter", 1, 0, blob)]
            if mutation == "slot": records[0] = ("demo.counter", 1, 3, blob)
            if mutation == "duplicate": records.append(("demo.counter", 1, 1, blob))
            if mutation == "unsafe-id": records[0] = ("../escape", 1, 0, blob)
            add_packages(data, records)
            if mutation == "crc": data[0xF10020] ^= 1
            if mutation == "unknown": data[0xF10000:0xF10008] = b"TRDIR002"
            if mutation == "dirty-empty": data[0xF10000:0xF12000] = b"\xff" * 8192
            with self.subTest(mutation=mutation), self.assertRaises(ValueError):
                self.inspect(data)

    def test_digest_matching_malformed_package_header_is_rejected(self):
        for offset, value in [(0, b"BADMAGIC"), (12, struct.pack("<I", 1)),
                              (32, struct.pack("<I", 2)), (56, b"other.app\0"),
                              (152, b"\0" * 32)]:
            data = backup()
            blob = bytearray(package())
            blob[offset:offset + len(value)] = value
            add_packages(data, [("demo.counter", 1, 0, bytes(blob))])
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                self.inspect(data)

    def test_export_requires_new_directory_and_preserves_existing_files(self):
        data = backup()
        add_packages(data, [("demo.counter", 1, 0, package())])
        dest = Path(self.tmp.name) / "existing"
        dest.mkdir()
        sentinel = dest / "keep.txt"
        sentinel.write_bytes(b"keep")
        with self.assertRaises(ValueError):
            self.inspect(data, export_dir=dest)
        self.assertEqual(sentinel.read_bytes(), b"keep")

    def test_cli_unsafe_shrink_returns_report_and_nonzero(self):
        self.path.write_bytes(backup([(0x500000, 64)]))
        result = subprocess.run([sys.executable, str(TOOL), str(self.path)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertFalse(json.loads(result.stdout)["assets"]["fits_5_mib"])


if __name__ == "__main__":
    unittest.main()

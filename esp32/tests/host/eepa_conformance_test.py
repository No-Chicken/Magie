#!/usr/bin/env python3
"""Adversarial tests for the independent, raw-only EEPA v2 utility."""
from __future__ import annotations

import ast
import hashlib
import importlib.util
import json
import struct
import sys
import unittest
from pathlib import Path


TOOL = (Path(__file__).parents[2] / "tools" / "wallpaper-animation" /
        "eepa_conformance.py")
SPEC = importlib.util.spec_from_file_location("eepa_conformance", TOOL)
assert SPEC is not None and SPEC.loader is not None
eepa = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(eepa)

FIXTURE_ROOT = (Path(__file__).parents[1] / "fixtures" /
                "wallpaper-animation")
VALID_FIXTURE = FIXTURE_ROOT / "eepa-two-frame-valid.bin"
BAD_FRAME_CRC_FIXTURE = FIXTURE_ROOT / "eepa-bad-frame-crc.bin"
TRANSFER_GOLDEN = FIXTURE_ROOT / "transfer-v2-golden.json"


class RawV2PackageTest(unittest.TestCase):
    def test_tracked_fixtures_have_frozen_bytes_and_hashes(self) -> None:
        valid = VALID_FIXTURE.read_bytes()
        bad_crc = BAD_FRAME_CRC_FIXTURE.read_bytes()
        golden = TRANSFER_GOLDEN.read_bytes()

        self.assertEqual(len(valid), 868_720)
        self.assertEqual(hashlib.sha256(valid).hexdigest(),
                         "af6becd9ecef3dbf89dcb4d8949e5d4b8ed85db45b724bc93d2d831f64c92f8f")
        self.assertEqual(len(bad_crc), 868_720)
        self.assertEqual(hashlib.sha256(bad_crc).hexdigest(),
                         "3e3a4cdf7cda0ff558850a25ade8c5906638b4193aea80f1931298c5d850a2fd")
        self.assertEqual(len(golden), 3_438_521)
        self.assertEqual(hashlib.sha256(golden).hexdigest(),
                         "75f7deedee8f6d0a88e43c6da1eebf027d7d4f04b7d3fbd4a033efd88cc0ec86")

        self.assertEqual(struct.unpack_from("<I", valid, 36)[0],
                         0x986784A3)
        self.assertEqual(struct.unpack_from("<I", valid, 76)[0],
                         0xCA02D5FC)
        self.assertEqual(struct.unpack_from("<I", valid, 92)[0],
                         0x285E9D43)
        self.assertEqual(struct.unpack_from("<I", bad_crc, 92)[0],
                         0x285E9D42)
        self.assertEqual(eepa.inspect_bytes(valid)["frame_count"], 2)
        with self.assertRaisesRegex(eepa.EepaError, "frame 1 CRC32"):
            eepa.inspect_bytes(bad_crc)
        trace = json.loads(golden.decode("utf-8"))
        self.assertEqual(trace["package_sha256"],
                         "af6becd9ecef3dbf89dcb4d8949e5d4b8ed85db45b724bc93d2d831f64c92f8f")

    def test_valid_two_frame_fixture_has_exact_raw_layout(self) -> None:
        package = eepa.build_fixture_bytes("valid")
        info = eepa.inspect_bytes(package)

        self.assertEqual(info["version"], 2)
        self.assertEqual(info["frame_count"], 2)
        self.assertEqual(info["frame_bytes"], 434_312)
        self.assertEqual(info["duration_ticks"], 200)
        self.assertEqual(info["payload_offset"], 96)
        self.assertEqual(info["total_length"], 868_720)
        self.assertEqual(info["frames"][0]["offset"], 96)
        self.assertEqual(info["frames"][1]["offset"], 434_408)
        self.assertNotIn("tile_width", info)
        self.assertNotIn("tile_height", info)
        self.assertNotIn("codec", info)

        self.assertEqual(package[96:96 + 434_312], bytes(434_312))
        self.assertEqual(package[434_408:434_410], b"\x00\xf8")
        self.assertEqual(package[434_410:], bytes(434_310))

    def test_valid_twelve_frame_boundary_is_accepted(self) -> None:
        package = eepa.build_fixture_bytes("valid", frame_count=12)
        info = eepa.inspect_bytes(package)
        self.assertEqual(info["frame_count"], 12)
        self.assertEqual(info["total_length"], 5_212_000)
        self.assertEqual(info["frames"][-1]["offset"], 4_777_688)

    def test_bad_header_crc_is_rejected(self) -> None:
        with self.assertRaisesRegex(eepa.EepaError, "header CRC32"):
            eepa.inspect_bytes(eepa.build_fixture_bytes("bad-header-crc"))

    def test_bad_frame_crc_is_rejected(self) -> None:
        with self.assertRaisesRegex(eepa.EepaError, "frame 1 CRC32"):
            eepa.inspect_bytes(eepa.build_fixture_bytes("bad-frame-crc"))

    def test_thirteen_frames_are_rejected(self) -> None:
        with self.assertRaisesRegex(eepa.EepaError, "frame count"):
            eepa.inspect_bytes(eepa.build_fixture_bytes("thirteen-frames"))

    def test_truncated_frame_is_rejected(self) -> None:
        with self.assertRaisesRegex(eepa.EepaError, "total length|truncated"):
            eepa.inspect_bytes(eepa.build_fixture_bytes("truncated-frame"))

    def test_trailing_byte_is_rejected(self) -> None:
        with self.assertRaisesRegex(eepa.EepaError, "total length|trailing"):
            eepa.inspect_bytes(eepa.build_fixture_bytes("trailing-byte"))

    def test_version_one_is_rejected(self) -> None:
        package = bytearray(eepa.build_fixture_bytes("valid"))
        package[4] = 1
        struct.pack_into("<I", package, 36, eepa.crc32(package[:36]))
        with self.assertRaisesRegex(eepa.EepaError, "version"):
            eepa.inspect_bytes(bytes(package))

    def test_reserved_header_and_directory_bytes_are_rejected(self) -> None:
        header = bytearray(eepa.build_fixture_bytes("valid"))
        header[6] = 1
        struct.pack_into("<I", header, 36, eepa.crc32(header[:36]))
        with self.assertRaisesRegex(eepa.EepaError, "reserved"):
            eepa.inspect_bytes(bytes(header))

        directory = bytearray(eepa.build_fixture_bytes("valid"))
        directory[64 + 10] = 1
        with self.assertRaisesRegex(eepa.EepaError, "reserved"):
            eepa.inspect_bytes(bytes(directory))


class RawV2TransferTraceTest(unittest.TestCase):
    def test_capabilities_and_begin_advertise_only_raw_v2(self) -> None:
        package = eepa.build_fixture_bytes("valid")
        caps = eepa.capabilities()
        begin = eepa.begin(package, "Blink")

        self.assertEqual(len(caps), 32)
        self.assertEqual(struct.unpack_from("<H", caps, 16)[0], 12)
        self.assertEqual(caps[24:28], bytes((0, 0, 2, 0)))
        self.assertEqual(eepa.crc32(caps[:28]),
                         struct.unpack_from("<I", caps, 28)[0])
        self.assertEqual(begin[:6], b"EEPW\x02\x01")
        self.assertEqual(struct.unpack_from("<H", begin, 24)[0], 2)
        self.assertEqual(begin[26], 2)
        self.assertEqual(begin[32:36], bytes(4))

    def test_trace_is_deterministic_and_self_verifying(self) -> None:
        package = eepa.build_fixture_bytes("valid")
        first = eepa.trace_for(package, "Blink")
        second = eepa.trace_for(package, "Blink")
        self.assertEqual(first, second)
        self.assertEqual(first["package_sha256"],
                         eepa.hashlib.sha256(package).hexdigest())
        self.assertEqual(first["frames"][0]["kind"], "Capabilities")
        self.assertEqual(first["frames"][-1]["kind"], "COMMIT")

    def test_tool_source_is_python_37_compatible(self) -> None:
        source = TOOL.read_text(encoding="utf-8")
        tree = ast.parse(source, filename=str(TOOL), feature_version=(3, 7))
        incompatible_write_calls = [
            node for node in ast.walk(tree)
            if isinstance(node, ast.Call) and
            isinstance(node.func, ast.Attribute) and
            node.func.attr == "write_text" and
            any(keyword.arg == "newline" for keyword in node.keywords)
        ]
        self.assertEqual(incompatible_write_calls, [],
                         "Path.write_text(newline=...) requires Python 3.10")
        builtin_generic_annotations = [
            node for node in ast.walk(tree)
            if isinstance(node, ast.Subscript) and
            isinstance(node.value, ast.Name) and
            node.value.id in {"list", "dict", "tuple", "set"}
        ]
        self.assertEqual(builtin_generic_annotations, [],
                         "built-in generic annotations require Python 3.9")


if __name__ == "__main__":
    unittest.main(testRunner=unittest.TextTestRunner(stream=sys.stdout,
                                                     verbosity=2))

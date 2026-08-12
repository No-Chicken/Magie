#!/usr/bin/env python3
"""Adversarial real-package tests for the independent EEPA inspector."""
from __future__ import annotations

import importlib.util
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


def replace_delta_tile(encoded: bytes, pixels: bytes) -> bytes:
    package = bytearray(eepa.build_fixture_bytes())
    directory = eepa.HEADER_BYTES + eepa.DIRECTORY_BYTES
    record_offset = eepa.u32(package, directory)
    encoded_offset = record_offset + 8
    package[encoded_offset:] = encoded
    struct.pack_into("<H", package, record_offset + 6, len(encoded))
    struct.pack_into("<I", package, directory + 4, 8 + len(encoded))
    struct.pack_into("<I", package, 28, len(package))
    frame = bytearray(eepa.FRAME_BYTES)
    eepa.write_tile(frame, 0, pixels)
    struct.pack_into("<I", package, directory + 16, eepa.crc32(frame))
    struct.pack_into("<I", package, 36, eepa.crc32(package[:36]))
    return bytes(package)


def structurally_decode(encoded: bytes) -> bytes:
    output = bytearray()
    cursor = 0
    while cursor < len(encoded):
        control = encoded[cursor]
        cursor += 1
        count = (control & 0x7F) + 1
        if control & 0x80:
            pixel = encoded[cursor:cursor + 2]
            if len(pixel) != 2:
                raise AssertionError("truncated repeat probe")
            output.extend(pixel * count)
            cursor += 2
        else:
            length = count * 2
            literal = encoded[cursor:cursor + length]
            if len(literal) != length:
                raise AssertionError("truncated literal probe")
            output.extend(literal)
            cursor += length
    return bytes(output)


class CanonicalPackBitsTest(unittest.TestCase):
    def assert_noncanonical(self, encoded: bytes, pixels: bytes) -> None:
        self.assertEqual(structurally_decode(encoded), pixels)
        with self.assertRaises(eepa.EepaError):
            eepa.inspect_bytes(replace_delta_tile(encoded, pixels))

    def test_literalized_repeat_is_rejected(self) -> None:
        pixel = b"\xcd\xab"
        pixels = pixel * 256
        encoded = (bytes((0x7F,)) + pixel * 128) * 2
        self.assert_noncanonical(encoded, pixels)

    def test_nonmaximal_repeat_is_rejected(self) -> None:
        pixel = b"\xcd\xab"
        pixels = pixel * 256
        encoded = (bytes((0xFE,)) + pixel + bytes((0xFF,)) + pixel +
                   bytes((0x00,)) + pixel)
        self.assert_noncanonical(encoded, pixels)

    def test_avoidable_literal_split_is_rejected(self) -> None:
        pixels = b"".join(struct.pack("<H", value)
                          for value in range(1, 257))
        encoded = bytearray()
        offset = 0
        for length in (64, 64, 128):
            encoded.append(length - 1)
            encoded.extend(pixels[offset * 2:(offset + length) * 2])
            offset += length
        self.assert_noncanonical(bytes(encoded), pixels)

    def test_127_128_129_run_boundaries_are_canonical(self) -> None:
        first = b"\x11\x11"
        second = b"\x22\x22"
        pixels = first * 127 + second * 129
        encoded = (bytes((0xFE,)) + first + bytes((0xFF,)) + second +
                   bytes((0x00,)) + second)
        info = eepa.inspect_bytes(replace_delta_tile(encoded, pixels))
        self.assertEqual(info["frames"], 2)
        self.assertEqual(eepa.encode_packbits(pixels), encoded)


if __name__ == "__main__":
    unittest.main(testRunner=unittest.TextTestRunner(stream=sys.stdout,
                                                     verbosity=2))

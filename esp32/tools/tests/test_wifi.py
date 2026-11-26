import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "cli"))
import wifi


class StationProfileTests(unittest.TestCase):
    def test_uses_utf8_byte_lengths(self):
        self.assertEqual(wifi.profile("家", "abcdefgh"), b"\x03\x08" + "家".encode() + b"abcdefgh")
        with self.assertRaises(ValueError):
            wifi.profile("家" * 11, "abcdefgh")

    def test_open_and_full_length_ssids(self):
        self.assertEqual(wifi.profile("x" * 32, ""), bytes([32, 0]) + b"x" * 32)
        for ssid, password in [("", ""), ("a\0b", ""), ("abc", "1234"), ("abc", "x" * 64)]:
            with self.subTest(ssid=ssid), self.assertRaises(ValueError):
                wifi.profile(ssid, password)

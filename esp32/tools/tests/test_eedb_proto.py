"""EEDB framing must match the firmware, and release defaults must never enable the bridge."""
import re
import struct
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'internal'))
import eedb_proto as proto

# 与 tests/host/eedb/test_eedb_frame.c 共用的测试向量。
TAP_REQ = bytes.fromhex('45 45 44 42 01 11 07 00 00 00 06 00 00 00 e9 00 78 00 00 00 dd 86 59 48')
TAP_OK = bytes.fromhex('45 45 44 42 01 91 07 00 00 00 02 00 00 00 00 00 e6 1e fd 57')


class FakePort:
    def __init__(self, replies):
        self.replies, self.rx, self.written = replies, bytearray(), []

    @property
    def in_waiting(self):
        return len(self.rx)

    def read(self, size):
        data, self.rx = bytes(self.rx[:size]), self.rx[size:]
        return data

    def write(self, data):
        self.written.append(data)
        if data[5] == proto.HELLO:   # 推送用的 HELLO，测试里不需要回复
            return len(data)
        seq = struct.unpack_from('<I', data, 6)[0]
        self.rx += self.replies.pop(0)(data[5], seq)
        return len(data)


def reply(status=0, body=b''):
    def make(msg_type, seq):
        payload = struct.pack('<H', status) + body
        head = struct.pack('<BBII', 1, msg_type | 0x80, seq, len(payload)) + payload
        import zlib
        return b'I (5) log line\n' + b'EEDB' + head + struct.pack('<I', zlib.crc32(head))
    return make


class EedbProtoTests(unittest.TestCase):
    def test_vectors(self):
        self.assertEqual(proto.encode(proto.TAP, 7, struct.pack('<hhH', 233, 120, 0)), TAP_REQ)
        # "EEE" 的后两个字节仍是魔数前缀：接上 "EDB…" 就是一个完整帧。
        frames = proto.FrameReader().feed(b'noise EEE' + TAP_OK[2:] + TAP_OK)
        self.assertEqual(frames, [(0x91, 7, b'\x00\x00')] * 2)

    def test_reader_keeps_logs_and_skips_bad_frames(self):
        reader = proto.FrameReader()
        bad = bytearray(TAP_OK)
        bad[-1] ^= 1
        frames = reader.feed(b'I (1) boot\n' + bytes(bad) + TAP_OK)
        self.assertEqual(len(frames), 1)
        self.assertIn('I (1) boot', reader.take_log())

    def test_bridge_matches_seq_and_raises_status(self):
        port = FakePort([reply(body=b'{"page":"apps"}'), reply(status=7)])
        bridge = proto.Bridge(port, timeout=0.5)
        self.assertEqual(bridge.json(proto.UI_PAGE), {'page': 'apps'})
        with self.assertRaises(proto.EedbError) as error:
            bridge.call(proto.APP_LAUNCH, proto.app_id_field('demo.pixel-quest'))
        self.assertEqual(error.exception.status, 7)
        # 每个请求后紧跟一个 HELLO，把卡在设备发送端的回复推出来。
        self.assertEqual([frame[5] for frame in port.written], [proto.UI_PAGE, proto.HELLO, proto.APP_LAUNCH, proto.HELLO])
        self.assertEqual(len(port.written[2]), 14 + 64 + 4)

    def test_payload_helpers(self):
        self.assertEqual(proto.pad_buttons(['a', 'right']), 0x8001)
        with self.assertRaises(ValueError):
            proto.pad_buttons(['home'])
        with self.assertRaises(ValueError):
            proto.app_id_field('x' * 64)
        self.assertEqual(proto.rgb565_to_rgb(b'\x00\xf8\xe0\x07\x1f\x00'), bytes([255, 0, 0, 0, 255, 0, 0, 0, 255]))


class ReleaseGuardTests(unittest.TestCase):
    def test_release_defaults_never_enable_eedb(self):
        for path in ROOT.glob('sdkconfig.defaults*'):
            text = path.read_text(encoding='utf-8')
            self.assertNotRegex(text, r'(?m)^CONFIG_EEBADGE_EEDB=y', path.name)
        self.assertRegex((ROOT / 'sdkconfig.dev').read_text(encoding='utf-8'), r'(?m)^CONFIG_EEBADGE_EEDB=y')

    def test_cmake_refuses_eedb_outside_dev_profile(self):
        cmake = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
        self.assertTrue(re.search(r'CONFIG_EEBADGE_EEDB AND NOT EEBADGE_DEV\)\s*\n\s*message\(FATAL_ERROR', cmake))


if __name__ == '__main__':
    unittest.main()

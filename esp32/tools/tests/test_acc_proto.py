"""Accessory protocol framing and device session must match the firmware byte for byte."""
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'internal'))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'dev'))
import acc_proto as proto

# PROTOCOL.md 测试向量；tests/host/acc_proto/test_acc_proto.c 校验同一组字节。
PAD_INNER = bytes.fromhex('01 10 05 0A 01 80 00 00 7F 00 00 00 00 00 4B 98')
PAD_WIRE = bytes.fromhex('07 01 10 05 0A 01 80 01 02 7F 01 01 01 01 03 4B 98 00')
HELLO_INNER = bytes.fromhex('01 01 00 16 00 01 00 00 01 00 00 01 0F F3 00 00 00 00 07 44 49 59 20 50 61 64 9E 95')
HELLO_WIRE = bytes.fromhex('03 01 01 02 16 02 01 01 02 01 01 04 01 0F F3 01 01 01 0B 07 44 49 59 20 50 61 64 9E 95 00')
WELCOME_INNER = bytes.fromhex('01 02 00 04 00 00 01 00 39 AC')
WELCOME_WIRE = bytes.fromhex('03 01 02 02 04 01 02 01 03 39 AC 00')
DIY_HELLO = proto.hello_payload(product_id=1, fw_version=0x0100, buttons_present=0xF30F, name='DIY Pad')


class ProtoTests(unittest.TestCase):
    def test_text_and_prompt_vectors(self):
        chunks = proto.text_chunks(7, 1, b'12345678')
        self.assertEqual(proto.frame(proto.MSG_INPUT_TEXT, 0, chunks[0]),
                         bytes.fromhex('01 11 00 0c 07 01 08 00 31 32 33 34 35 36 37 38 f3 26'))
        self.assertEqual(proto.parse_prompt(bytes.fromhex('01 01 40 03 4b 65 79')),
                         dict(field=1, secret=True, max=64, label='Key'))
        self.assertEqual(proto.parse_text_ack(b'\x07\x01\x02'), (7, 1, 2))

    def test_text_boundaries(self):
        chunks = proto.text_chunks(9, 1, b'x' * 64)
        self.assertEqual([c[:4] for c in chunks], [bytes((9,1,64,0)), bytes((9,1,64,54))])
        self.assertEqual([len(c[4:]) for c in chunks], [54, 10])
        self.assertEqual(proto.text_chunks(1, 0, b''), [bytes((1,0,0,0))])
        for bad in (b'\xff', b'\x7f', b'\n', b'x' * 129):
            with self.assertRaises(ValueError):
                proto.text_chunks(1, 0, bad)

    def test_vectors(self):
        self.assertEqual(proto.crc16(b'123456789'), 0x29B1)
        pad = proto.gamepad_payload(buttons=(1 << 0) | (1 << 15), lx=127)
        self.assertEqual(proto.frame(proto.MSG_INPUT_GAMEPAD, 5, pad), PAD_INNER)
        self.assertEqual(proto.wire(PAD_INNER), PAD_WIRE)
        self.assertEqual(proto.frame(proto.MSG_HELLO, 0, DIY_HELLO), HELLO_INNER)
        self.assertEqual(proto.wire(HELLO_INNER), HELLO_WIRE)
        self.assertEqual(proto.frame(proto.MSG_WELCOME, 0, bytes([0, 0, 1, 0])), WELCOME_INNER)
        self.assertEqual(proto.wire(WELCOME_INNER), WELCOME_WIRE)

    def test_decode_rejects(self):
        self.assertEqual(proto.decode(PAD_INNER)[0], proto.MSG_INPUT_GAMEPAD)
        for bad in (PAD_INNER[:5], PAD_INNER[:-1], PAD_INNER[:5] + b'\x81' + PAD_INNER[6:],
                    b'\x02' + PAD_INNER[1:]):
            with self.assertRaises(ValueError):
                proto.decode(bad)

    def test_reader_resyncs_after_noise(self):
        reader = proto.FrameReader()
        frames = list(reader.feed(b'\x55\xaa' + PAD_WIRE + PAD_WIRE + b'\x00\x00' + WELCOME_WIRE))
        self.assertEqual([f[0] for f in frames], [proto.MSG_INPUT_GAMEPAD, proto.MSG_WELCOME])
        self.assertEqual(reader.bad, 1)

    def test_cobs_round_trip(self):
        for raw in (b'', b'\x00' * 300, bytes(range(1, 256)) * 2, b'\x11' * 254):
            self.assertEqual(proto.cobs_decode(proto.cobs_encode(raw)), raw)


class DeviceSessionTests(unittest.TestCase):
    def setUp(self):
        self.sent = []
        self.dev = proto.DeviceSession(self.sent.append, DIY_HELLO)

    def types(self):
        reader = proto.FrameReader()
        return [f[0] for data in self.sent for f in reader.feed(data)]

    def test_handshake_input_bye_and_timeout(self):
        self.dev.tick(0)
        self.assertEqual(self.sent, [HELLO_WIRE])
        self.dev.tick(99)
        self.assertEqual(len(self.sent), 1)
        self.dev.on_frame(110, proto.MSG_WELCOME, bytes([0, 0, 1, 0]))
        self.assertTrue(self.dev.active)
        self.assertEqual(self.types()[-1], proto.MSG_INPUT_GAMEPAD)
        self.dev.set_input(112, proto.gamepad_payload(buttons=1))
        self.assertEqual(len(self.sent), 2)       # 4 ms 最小间隔
        self.dev.tick(114)
        self.assertEqual(len(self.sent), 3)
        self.dev.on_frame(120, proto.MSG_BYE, bytes([proto.BYE_REHELLO]))
        self.assertFalse(self.dev.active)
        self.assertEqual(self.types()[-1], proto.MSG_HELLO)
        self.dev.on_frame(130, proto.MSG_WELCOME, bytes([0, 0, 2, 0]))
        self.dev.tick(130 + proto.TIMEOUT_MS)
        self.assertFalse(self.dev.active)
        self.assertEqual(self.types()[-1], proto.MSG_HELLO)

    def test_rejected_slows_hello(self):
        self.dev.tick(0)
        self.dev.on_frame(10, proto.MSG_WELCOME, bytes([2, 0, 0, 0]))
        self.dev.tick(999)
        self.assertEqual(len(self.sent), 1)
        self.dev.tick(1000)
        self.assertEqual(len(self.sent), 2)


class FakeSerial:
    def __init__(self, **_):
        self.rx, self.tx = bytearray(), bytearray()

    def open(self):
        pass

    @property
    def in_waiting(self):
        return len(self.rx)

    def read(self, size):
        data, self.rx = bytes(self.rx[:size]), self.rx[size:]
        return data

    def write(self, data):
        self.tx += data


class EmulatorTests(unittest.TestCase):
    def test_emulator_hello_then_input_after_welcome(self):
        import acc_emulator
        clock = [1000]
        with patch.object(acc_emulator.serial, 'Serial', FakeSerial), \
             patch.object(acc_emulator, 'now_ms', lambda: clock[0]):
            emu = acc_emulator.Emulator('COM0', proto.UART_BAUD)
            emu.tick()
            reader = proto.FrameReader()
            self.assertEqual([f[0] for f in reader.feed(bytes(emu.serial.tx))], [proto.MSG_HELLO])
            emu.serial.rx += WELCOME_WIRE
            clock[0] += 10
            emu.tick()
            self.assertTrue(emu.session.active and emu.welcomes == 1)
            clock[0] += proto.MIN_GAP_MS
            emu.set(acc_emulator.B['a'])
            frames = list(proto.FrameReader().feed(bytes(emu.serial.tx)))
            self.assertEqual(frames[-1][0], proto.MSG_INPUT_GAMEPAD)
            self.assertEqual(frames[-1][2][:4], (1).to_bytes(4, 'little'))


if __name__ == '__main__':
    unittest.main()

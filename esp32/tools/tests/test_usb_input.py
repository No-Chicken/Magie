import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "dev"))
import usb_input
import acc_proto as proto
import ota_transport as eeot


class FakeBadge:
    """EEOT ACC on a fake port: answers each request with queued badge frames,
    holding the newest reply until the next request like the S31 USB driver can."""

    def __init__(self, hold=False, status=0, deaf=0):
        self.deaf = deaf  # requests ignored before the receiver starts
        self.queue = []
        self.out = bytearray()
        self.held = b""
        self.hold = hold
        self.status = status
        self.decoder = eeot.FrameDecoder()
        self.got = []
        self.dtr = self.rts = True
        self.port = None

    def open(self):
        assert not self.dtr and not self.rts

    def close(self):
        pass

    @property
    def in_waiting(self):
        return len(self.out)

    def read(self, size):
        data, self.out[:] = bytes(self.out[:size]), self.out[size:]
        return data

    def badge(self, msg_type, payload):
        self.queue.append(proto.frame(msg_type, 0, bytes(payload)))

    def write(self, data):
        for kind, seq, payload in self.decoder.feed(data):
            assert kind == usb_input.ACC
            if self.deaf:
                self.deaf -= 1
                continue
            if payload:
                msg_type, _, body = proto.decode(payload)
                self.got.append((msg_type, body))
                if msg_type == proto.MSG_HELLO:
                    self.badge(proto.MSG_WELCOME, [0, 0, 1, 0])
                    self.badge(proto.MSG_TEXT_PROMPT, [1, 1, 64, 3]+list(b"Key"))
                    self.badge(proto.MSG_TEXT_FOCUS, struct.pack("<HBBHB", 5, 1, 0, 32, 4) + b"SSID")
                    self.badge(proto.MSG_TEXT_SET, struct.pack("<HBhHH", 5, 0, 3, 3, 0) + b"lab")
                elif msg_type == proto.MSG_INPUT_TEXT:
                    self.badge(proto.MSG_TEXT_ACK, [body[0], body[1], 0])
                elif msg_type == proto.MSG_TEXT_EDIT:
                    edit_id = struct.unpack_from("<H", body, 2)[0]
                    self.badge(proto.MSG_EDIT_ACK, struct.pack("<HHB", edit_id, 6, 0))
            reply = struct.pack("<IB", self.status, 0)
            budget = 253
            while self.queue and len(self.queue[0]) <= budget:
                budget -= len(self.queue[0])
                reply += self.queue.pop(0)
            reply = reply[:4] + bytes([len(self.queue)]) + reply[5:]
            frame = eeot.encode_frame(kind | 0x80, seq, reply)
            if self.hold:
                self.out += self.held
                self.held = frame
            else:
                self.out += frame
        return len(data)


def session(badge, caps=proto.CAP_GAMEPAD | proto.CAP_TEXT | proto.CAP_FOCUS):
    lines = []
    s = usb_input.Session(lambda on_frame: usb_input.Link("COM0", on_frame, lambda **_: badge), caps, lines.append)
    return s, lines


class UsbInputTests(unittest.TestCase):
    def test_reply_parsing(self):
        hello = proto.frame(proto.MSG_WELCOME, 0, bytes([0, 0, 1, 0]))
        status, pending, frames = usb_input.parse_reply(struct.pack("<IB", 0, 2) + hello)
        self.assertEqual((status, pending, frames[0][0]), (0, 2, proto.MSG_WELCOME))
        with self.assertRaises(ValueError):
            usb_input.parse_reply(b"\0\0\0")

    def test_pad_words(self):
        buttons, axes = usb_input.parse_pad(["a+right", "lx=100", "lt=200"])
        self.assertEqual(buttons, 1 | 1 << 15 | 1 << 6)
        self.assertEqual(axes, {"lx": 100, "lt": 200})

    def test_handshake_text_focus_and_pad(self):
        for hold in (False, True):
            badge = FakeBadge(hold=hold)
            s, lines = session(badge)
            s.handshake()
            self.assertTrue(s.welcome)
            self.assertEqual(s.prompts[1]["label"], "Key")
            self.assertEqual((s.focus["hint"], s.value), ("SSID", b"lab"))
            self.assertEqual(s.submit_field(1, b"hunter2"), "OK")
            self.assertEqual(s.edit(b"home"), "OK")
            s.set_pad(*usb_input.parse_pad(["a"]))
            self.assertIn((proto.MSG_INPUT_GAMEPAD, proto.gamepad_payload(1)), badge.got)
            s.bye()
            self.assertEqual(badge.got[-1], (proto.MSG_BYE, bytes([proto.BYE_NORMAL])))

    def test_handshake_waits_for_on_demand_receiver(self):
        badge = FakeBadge(deaf=12)
        s, _ = session(badge)
        self.assertGreater(s.handshake(), 0)
        self.assertTrue(s.welcome)

    def test_no_foreground_app(self):
        s, _ = session(FakeBadge(status=0x103))
        with self.assertRaisesRegex(RuntimeError, "no foreground app"):
            s.handshake()


if __name__ == "__main__":
    unittest.main()

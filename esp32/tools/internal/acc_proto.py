"""The accessory half of the pogo protocol (components/acc_proto/PROTOCOL.md).

Byte layout and the device-side session mirror components/acc_proto: the C and
Python unit tests check the same test vectors, so a mismatch fails on the host
instead of as "the badge never sends WELCOME".
"""
import struct

VERSION = 1
UART_BAUD = 115200
FRAME_MAX = 64
PAYLOAD_MAX = 58

MSG_NOP, MSG_HELLO, MSG_WELCOME, MSG_BYE = 0x00, 0x01, 0x02, 0x03
MSG_INPUT_GAMEPAD, MSG_HOST_STATE = 0x10, 0x20
CAP_GAMEPAD, CAP_TEXT = 1, 2
MSG_INPUT_TEXT, MSG_TEXT_ACK, MSG_TEXT_PROMPT = 0x11, 0x21, 0x22
TEXT_MAX, TEXT_CHUNK_MAX, TEXT_FIELDS, PROMPT_LABEL_MAX = 128, 54, 4, 32
TEXT_OK, TEXT_INVALID, TEXT_BUSY = 0, 1, 2
PROMPT_SECRET = 1
WELCOME_OK = 0
BYE_NORMAL, BYE_ERROR, BYE_REHELLO = 0, 1, 2

# 按位置定义（W3C Standard Gamepad）：A 下、B 右、X 左、Y 上；bit16 HOME 归宿主。
BUTTONS = {
    "a": 0, "b": 1, "x": 2, "y": 3, "lb": 4, "rb": 5, "lt": 6, "rt": 7,
    "select": 8, "start": 9, "l3": 10, "r3": 11,
    "up": 12, "down": 13, "left": 14, "right": 15, "home": 16,
}
BUTTONS.update({f"fn{n}": 23 + n for n in range(1, 9)})

HELLO_MS, REJECTED_MS, MIN_GAP_MS, HEARTBEAT_MS, TIMEOUT_MS = 100, 1000, 4, 100, 600


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else crc << 1
            crc &= 0xFFFF
    return crc


def cobs_encode(raw: bytes) -> bytes:
    out, block = bytearray(), bytearray()
    for byte in raw:
        if byte:
            block.append(byte)
            if len(block) < 254:
                continue
        out.append(len(block) + 1)
        out += block
        block.clear()
    out.append(len(block) + 1)
    out += block
    return bytes(out)


def cobs_decode(data: bytes) -> bytes:
    out, i = bytearray(), 0
    while i < len(data):
        code = data[i]
        i += 1
        if code == 0 or i + code - 1 > len(data):
            raise ValueError("bad COBS block")
        out += data[i:i + code - 1]
        i += code - 1
        if code != 0xFF and i < len(data):
            out.append(0)
    return bytes(out)


def frame(msg_type: int, seq: int, payload: bytes = b"") -> bytes:
    """Inner frame: ver, type, seq, len, payload, crc16 (LE)."""
    if len(payload) > PAYLOAD_MAX:
        raise ValueError("payload too long")
    raw = bytes([VERSION, msg_type, seq & 0xFF, len(payload)]) + payload
    return raw + struct.pack("<H", crc16(raw))


def wire(inner: bytes) -> bytes:
    return cobs_encode(inner) + b"\x00"


def decode(inner: bytes):
    """Returns (type, seq, payload); raises ValueError like acc_frame_decode."""
    if not 6 <= len(inner) <= FRAME_MAX:
        raise ValueError("short")
    if 4 + inner[3] + 2 != len(inner):
        raise ValueError("len")
    if crc16(inner[:-2]) != struct.unpack("<H", inner[-2:])[0]:
        raise ValueError("crc")
    if inner[0] != VERSION:
        raise ValueError("ver")
    return inner[1], inner[2], inner[4:-2]


def hello_payload(product_id=1, fw_version=0x0100, buttons_present=0, axes_present=0,
                  name="", vendor_id=0, caps=CAP_GAMEPAD, outputs=0, proto_minor=0) -> bytes:
    raw = name.encode("ascii")
    if len(raw) > 32:
        raise ValueError("name too long")
    return struct.pack("<BBHHHIBBB", proto_minor, caps, vendor_id, product_id, fw_version,
                       buttons_present, axes_present, outputs, len(raw)) + raw


def _decode_text(raw: bytes) -> str:
    try:
        value = raw.decode("utf-8")
    except UnicodeDecodeError:
        raise ValueError("invalid UTF-8") from None
    if any(ord(c) < 32 or ord(c) == 127 for c in value):
        raise ValueError("control character in text")
    return value


def text_chunks(txn: int, field: int, text: bytes) -> list[bytes]:
    total = len(text)
    if not 0 <= txn <= 255 or not 0 <= field < TEXT_FIELDS or total > TEXT_MAX:
        raise ValueError("invalid text header")
    _decode_text(text)
    return [bytes((txn, field, total, offset)) + text[offset:offset + TEXT_CHUNK_MAX]
            for offset in range(0, max(total, 1), TEXT_CHUNK_MAX)]


def parse_prompt(payload: bytes) -> dict:
    if len(payload) < 4:
        raise ValueError("short TEXT_PROMPT")
    field, flags, maximum, label_len = payload[:4]
    if (field >= TEXT_FIELDS or flags & ~PROMPT_SECRET or maximum > TEXT_MAX or
            label_len > PROMPT_LABEL_MAX or len(payload) != 4 + label_len):
        raise ValueError("invalid TEXT_PROMPT")
    return dict(field=field, secret=bool(flags & PROMPT_SECRET), max=maximum,
                label=_decode_text(payload[4:]))


def parse_text_ack(payload: bytes) -> tuple[int, int, int]:
    if len(payload) != 3 or payload[1] >= TEXT_FIELDS or payload[2] > TEXT_BUSY:
        raise ValueError("invalid TEXT_ACK")
    return payload[0], payload[1], payload[2]


def gamepad_payload(buttons=0, lx=0, ly=0, rx=0, ry=0, lt=0, rt=0) -> bytes:
    return struct.pack("<IbbbbBB", buttons, lx, ly, rx, ry, lt, rt)


class FrameReader:
    """Splits the UART stream on 0x00 and yields valid inner frames as (type, seq, payload)."""

    def __init__(self):
        self.buf = bytearray()
        self.bad = 0

    def feed(self, data: bytes):
        for byte in data:
            if byte:
                self.buf.append(byte)
                continue
            body, self.buf = bytes(self.buf), bytearray()
            if not body:
                continue
            try:
                yield decode(cobs_decode(body))
            except ValueError:
                self.bad += 1


class DeviceSession:
    """Pogo session for the gamepad emulator. send() receives UART wire bytes."""

    def __init__(self, send, hello: bytes):
        self.send_wire, self.hello = send, hello
        self.active = self.rejected = False
        self.hello_due, self.dirty = True, False
        self.seq = self.session = 0
        self.last_hello = self.last_rx = self.last_input = 0
        self.pad = gamepad_payload()

    def _send(self, msg_type, payload=b""):
        self.send_wire(wire(frame(msg_type, self.seq, payload)))
        self.seq = (self.seq + 1) & 0xFF

    def _hello(self, now):
        self.last_hello, self.hello_due = now, False
        self._send(MSG_HELLO, self.hello)

    def _input(self, now):
        self.last_input, self.dirty = now, False
        self._send(MSG_INPUT_GAMEPAD, self.pad)

    def _idle(self):
        self.active = self.rejected = False
        self.hello_due = True

    def set_input(self, now, payload: bytes):
        if not self.hello[1] & CAP_GAMEPAD or payload == self.pad:
            return
        self.pad, self.dirty = payload, True
        if self.active and now - self.last_input >= MIN_GAP_MS:
            self._input(now)

    def on_frame(self, now, msg_type, payload):
        if msg_type == MSG_BYE:
            # 任何 BYE（含 REHELLO）都回到 IDLE 并马上重新握手。
            self._idle()
            self._hello(now)
        elif msg_type == MSG_WELCOME and len(payload) == 4:
            self.last_rx = now
            if payload[0] != WELCOME_OK:
                self.active, self.rejected = False, True
                return
            self.active, self.session = True, payload[2]
            self.last_input = now
            if self.hello[1] & CAP_GAMEPAD:
                self._input(now)
        elif msg_type == MSG_HOST_STATE and self.active:
            self.last_rx = now

    def tick(self, now):
        if not self.active:
            period = REJECTED_MS if self.rejected else HELLO_MS
            if self.hello_due or now - self.last_hello >= period:
                self._hello(now)
            return
        if now - self.last_rx >= TIMEOUT_MS:
            self._idle()
            self._hello(now)
            return
        since = now - self.last_input
        if (self.dirty and since >= MIN_GAP_MS) or since >= HEARTBEAT_MS:
            if self.hello[1] & CAP_GAMEPAD:
                self._input(now)
            else:
                self.last_input = now
                self._send(MSG_NOP)

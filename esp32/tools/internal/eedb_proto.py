"""PC half of the EEDB USB debug bridge (tools/docs/EEDB.md).

Frame layout and command sizes must match components/svc/svc_eedb_frame.h; the
C and Python unit tests check the same test vector.
"""
import json
import struct
import time
import zlib

MAGIC = b"EEDB"
VERSION = 1
HEADER = 14
DATA_MAX = 4096

HELLO, STATUS, REBOOT = 0x01, 0x02, 0x03
TOUCH, TAP, SWIPE = 0x10, 0x11, 0x12
KEY, GAMEPAD, MOTION = 0x20, 0x21, 0x22
CAPTURE, READ, RELEASE = 0x30, 0x31, 0x32
UI_TREE, UI_PAGE = 0x40, 0x41
APP_LIST, APP_LAUNCH, APP_STOP, APP_REMOVE = 0x50, 0x51, 0x52, 0x53

STATUS_NAMES = {0: "OK", 1: "BAD_LEN", 2: "BAD_ARG", 3: "BUSY", 4: "NOT_SUPPORTED", 5: "PRIVATE",
                6: "RATE_LIMIT", 7: "NOT_FOUND", 8: "TIMEOUT", 9: "FAILED"}
KEY_ACTIONS = {"down": 0, "up": 1, "short": 2, "double": 3, "long": 4}
# 手柄按键按位置定义（W3C Standard Gamepad）；bit16..23 由宿主保留，不能注入。
PAD_BUTTONS = {
    "a": 0, "b": 1, "x": 2, "y": 3, "lb": 4, "rb": 5, "lt": 6, "rt": 7, "select": 8, "start": 9,
    "l3": 10, "r3": 11, "up": 12, "down": 13, "left": 14, "right": 15,
}
PAD_BUTTONS.update({f"fn{n}": 23 + n for n in range(1, 9)})


class EedbError(Exception):
    def __init__(self, status, command):
        super().__init__(f"{command}: {STATUS_NAMES.get(status, status)}")
        self.status = status


def encode(msg_type: int, seq: int, payload: bytes = b"") -> bytes:
    body = struct.pack("<BBII", VERSION, msg_type, seq, len(payload)) + payload
    return MAGIC + body + struct.pack("<I", zlib.crc32(body))


class FrameReader:
    """Pulls EEDB frames out of a byte stream that also carries plain log text."""

    def __init__(self):
        self.buf = bytearray()
        self.log = bytearray()

    def feed(self, data: bytes):
        self.buf += data
        frames = []
        while True:
            start = self.buf.find(MAGIC)
            if start < 0:
                keep = 3 if len(self.buf) >= 3 else len(self.buf)
                self.log += self.buf[:len(self.buf) - keep]
                del self.buf[:len(self.buf) - keep]
                return frames
            self.log += self.buf[:start]
            del self.buf[:start]
            if len(self.buf) < HEADER:
                return frames
            version, msg_type, seq, length = struct.unpack_from("<BBII", self.buf, 4)
            if version != VERSION or length > DATA_MAX + 2:
                del self.buf[:1]
                continue
            total = HEADER + length + 4
            if len(self.buf) < total:
                return frames
            body = bytes(self.buf[4:HEADER + length])
            crc = struct.unpack_from("<I", self.buf, HEADER + length)[0]
            if crc != zlib.crc32(body):
                del self.buf[:1]
                continue
            payload = bytes(self.buf[HEADER:HEADER + length])
            del self.buf[:total]
            frames.append((msg_type, seq, payload))

    def take_log(self) -> str:
        text = self.log.decode("utf-8", "replace")
        self.log.clear()
        return text


def pad_buttons(names) -> int:
    value = 0
    for name in names:
        if name.lower() not in PAD_BUTTONS:
            raise ValueError(f"unknown gamepad button {name}")
        value |= 1 << PAD_BUTTONS[name.lower()]
    return value


def app_id_field(app_id: str) -> bytes:
    raw = app_id.encode("ascii")
    if not raw or len(raw) >= 64:
        raise ValueError("app_id must be 1..63 ASCII bytes")
    return raw.ljust(64, b"\0")


def rgb565_to_rgb(data: bytes) -> bytes:
    out = bytearray(len(data) // 2 * 3)
    for i in range(len(data) // 2):
        v = data[2 * i] | data[2 * i + 1] << 8
        r, g, b = v >> 11, (v >> 5) & 0x3F, v & 0x1F
        out[3 * i:3 * i + 3] = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    return bytes(out)


class Bridge:
    """One request at a time over an open pyserial port; logs collect in reader.log."""

    def __init__(self, port, timeout=3.0):
        self.port, self.timeout = port, timeout
        self.reader = FrameReader()
        self.seq = int(time.time()) & 0xFFFF

    def call(self, msg_type: int, payload: bytes = b"", timeout=None) -> bytes:
        self.seq = (self.seq + 1) & 0xFFFFFFFF
        self.port.write(encode(msg_type, self.seq, payload))
        end = time.monotonic() + (timeout or self.timeout)
        while time.monotonic() < end:
            data = self.port.read(self.port.in_waiting or 1)
            for reply_type, seq, body in self.reader.feed(data):
                if reply_type == (msg_type | 0x80) and seq == self.seq:
                    status = struct.unpack_from("<H", body)[0] if len(body) >= 2 else 9
                    if status:
                        raise EedbError(status, f"0x{msg_type:02x}")
                    return body[2:]
        raise TimeoutError(f"no EEDB reply to 0x{msg_type:02x} (development firmware with EEDB?)")

    def json(self, msg_type: int, payload: bytes = b"") -> dict:
        return json.loads(self.call(msg_type, payload).decode("utf-8"))

    def tap(self, x, y, hold_ms=0):
        self.call(TAP, struct.pack("<hhH", x, y, hold_ms), timeout=self.timeout + hold_ms / 1000)

    def swipe(self, x1, y1, x2, y2, ms):
        self.call(SWIPE, struct.pack("<hhhhH", x1, y1, x2, y2, ms), timeout=self.timeout + ms / 1000)

    def touch(self, action, x, y):
        self.call(TOUCH, struct.pack("<Bhh", action, x, y))

    def key(self, action, power=False):
        self.call(KEY, bytes([2 if power else 1, KEY_ACTIONS[action]]), timeout=self.timeout + 2)

    def gamepad(self, buttons=0, lx=0, ly=0, rx=0, ry=0, lt=0, rt=0, connected=True):
        self.call(GAMEPAD, struct.pack("<IbbbbBBB", buttons, lx, ly, rx, ry, lt, rt, 1 if connected else 0))

    def motion(self, enable, x=0, y=0, z=0):
        self.call(MOTION, struct.pack("<Bhhh", 1 if enable else 0, x, y, z))

    def capture(self, scale=1):
        """Returns (width, height, rgb565 little-endian bytes)."""
        w, h, size, fmt = struct.unpack("<HHIB", self.call(CAPTURE, bytes([scale]), timeout=self.timeout + 3))
        if fmt != 0:
            raise ValueError(f"unknown capture format {fmt}")
        data = bytearray()
        try:
            while len(data) < size:
                chunk = min(DATA_MAX, size - len(data))
                for attempt in range(3):
                    try:
                        data += self.call(READ, struct.pack("<IH", len(data), chunk))
                        break
                    except TimeoutError:
                        if attempt == 2:
                            raise
        finally:
            try:
                self.call(RELEASE)
            except (EedbError, TimeoutError):
                pass
        return w, h, bytes(data)

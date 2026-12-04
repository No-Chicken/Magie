#!/usr/bin/env python3
"""Drive a foreground Magie app over the Type-C cable (EEOT ACC, acc_proto inner frames).

Open an app on the badge, then run for example:

    python tools/dev/usb_input.py --port COM9 --demo        # handshake, tap A, sweep the left stick
    python tools/dev/usb_input.py --port COM9               # interactive

Interactive lines:
    /pad a+right lx=100 lt=255   hold a gamepad state (buttons joined by +, axes key=value)
    /tap a                       press for 150 ms, then release
    /release                     release everything
    /home                        tap HOME (the badge returns to the app hall)
    N=text                       submit form field N (Level 8 text_prompt)
    text                         replace the focused box (Level 9 text_focus) and COMMIT
    /live text                   type text one character at a time into the focused box
    /cancel                      CANCEL the focused box
    /quit or EOF                 release, BYE, exit

The badge answers ACC only while an app is running and the cable is connected to a computer (USB
SOF seen). It starts the receiver on demand within about 100 ms of either becoming true, so the
first HELLOs may go unanswered; --demo prints how long the handshake took. Each request gets one
reply that carries the
badge's queued frames (WELCOME, TEXT_ACK, TEXT_PROMPT, TEXT_FOCUS, TEXT_SET, EDIT_ACK, HOST_STATE).
Like pogo, the session needs a frame at least every 100 ms (gamepad state or NOP) or the badge
releases all buttons after 350 ms.
"""
import argparse
import queue
import struct
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "internal"))
import acc_proto as proto
import ota_transport as eeot

ACC = 11
REPLY_HEAD = struct.Struct("<IB")
HEARTBEAT = 0.1
ACK_TIMEOUT = 0.3
NUDGE_AFTER = 0.05  # S31 may hold the last reply until the next device write.
STATUS_NAMES = {0x103: "no foreground app (INVALID_STATE)", 0x104: "bad frame length (INVALID_SIZE)"}


def parse_reply(payload: bytes):
    """Returns (status, pending, [(type, seq, payload), ...]) for one ACC reply."""
    if len(payload) < REPLY_HEAD.size:
        raise ValueError("short ACC reply")
    status, pending = REPLY_HEAD.unpack_from(payload)
    frames, at = [], REPLY_HEAD.size
    while at < len(payload):
        if at + 4 > len(payload):
            raise ValueError("truncated frame header")
        size = 4 + payload[at + 3] + 2
        frames.append(proto.decode(payload[at:at + size]))
        at += size
    return status, pending, frames


def parse_pad(words):
    buttons, axes = 0, {}
    for word in words:
        if "=" in word:
            key, value = word.split("=", 1)
            if key not in ("lx", "ly", "rx", "ry", "lt", "rt"):
                raise ValueError(f"unknown axis {key}")
            axes[key] = int(value)
        else:
            for name in word.split("+"):
                if name:
                    buttons |= 1 << proto.BUTTONS[name.lower()]
    for key in ("lt", "rt"):
        if axes.get(key, 0) >= 128:
            buttons |= 1 << proto.BUTTONS[key]
    return buttons, axes


class Link:
    """One ACC request at a time; every reply's frames go to on_frame."""

    def __init__(self, port, on_frame, serial_factory=None):
        if serial_factory is None:
            import serial
            serial_factory = serial.Serial
        self.serial = serial_factory(port=None, baudrate=115200, timeout=0.02, write_timeout=2)
        # Set before opening so the control lines never reset the chip.
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.port = port
        self.serial.open()
        self.decoder = eeot.FrameDecoder()
        self.sequence = 0
        self.on_frame = on_frame
        self.status = None

    def close(self):
        self.serial.close()

    def _send(self, payload):
        self.sequence = (self.sequence + 1) & 0xFFFFFFFF
        self.serial.write(eeot.encode_frame(ACC, self.sequence, payload))
        return self.sequence

    def _drain(self, wanted, deadline):
        pending = 0
        found = False
        while time.monotonic() < deadline and not found:
            data = self.serial.read(max(1, min(self.serial.in_waiting, 4096)))
            for kind, seq, payload in self.decoder.feed(data):
                if kind != ACC | 0x80:
                    continue  # firmware logs and other EEOT replies share the port
                status, pending, frames = parse_reply(payload)
                self.status = status
                for frame in frames:
                    self.on_frame(*frame)
                found = found or seq == wanted
        return found, pending

    def request(self, inner=b"", timeout=0.5):
        """Sends one ACC request; returns True once its reply arrived."""
        wanted = self._send(inner)
        start = time.monotonic()
        found, pending = self._drain(wanted, start + NUDGE_AFTER)
        while not found and time.monotonic() - start < timeout:
            self._send(b"")  # nudge: pushes out a held reply and collects queued frames
            found, pending = self._drain(wanted, time.monotonic() + NUDGE_AFTER)
        for _ in range(32):
            if not pending:
                break
            poll = self._send(b"")
            _, pending = self._drain(poll, time.monotonic() + 0.2)
        return found


class Session:
    def __init__(self, link_factory, caps, log=print):
        self.log = log
        self.seq = 0
        self.txn = 0
        self.edit_id = 0
        self.welcome = False
        self.pad = (0, {})
        self.prompts = {}
        self.focus = None
        self.value = b""
        self.set_parts = {}
        self.acks = {}
        self.edit_acks = {}
        self.caps = caps
        self.link = link_factory(self.on_frame)

    def frame(self, msg_type, payload=b""):
        inner = proto.frame(msg_type, self.seq, payload)
        self.seq = (self.seq + 1) & 0xFF
        return inner

    def send(self, msg_type, payload=b""):
        ok = self.link.request(self.frame(msg_type, payload))
        if self.link.status not in (None, 0):
            raise RuntimeError(STATUS_NAMES.get(self.link.status, f"badge status 0x{self.link.status:x}"))
        if not ok:
            raise TimeoutError("no ACC reply: is an app running, and is this firmware new enough?")

    def on_frame(self, msg_type, _seq, payload):
        if msg_type == proto.MSG_WELCOME:
            self.welcome = payload[0] == proto.WELCOME_OK
            self.log(f"WELCOME status={payload[0]} session={payload[2]}")
        elif msg_type == proto.MSG_BYE:
            self.welcome = False
            self.log(f"BYE reason={payload[0]}")
        elif msg_type == proto.MSG_TEXT_PROMPT:
            prompt = proto.parse_prompt(payload)
            if prompt["max"]:
                self.prompts[prompt["field"]] = prompt
                self.log(f"field {prompt['field']}: {prompt['label']} (max {prompt['max']}"
                         f"{', secret' if prompt['secret'] else ''})")
            else:
                self.prompts.pop(prompt["field"], None)
                self.log(f"field {prompt['field']} withdrawn")
        elif msg_type == proto.MSG_TEXT_ACK:
            txn, field, status = proto.parse_text_ack(payload)
            self.acks[(txn, field)] = status
        elif msg_type == proto.MSG_TEXT_FOCUS:
            focus = proto.parse_focus(payload)
            self.focus = focus if focus["focused"] else None
            self.set_parts = {}
            self.log(f"focus: {focus['hint']!r} max={focus['max']}" if self.focus else "focus left")
        elif msg_type == proto.MSG_TEXT_SET:
            part = proto.parse_set(payload)
            if part["masked"]:
                self.value = b""
                self.log(f"value: {'*' * part['total']}")
                return
            if part["offset"] == 0:
                self.set_parts = {}
            self.set_parts[part["offset"]] = part["data"]
            data = b"".join(self.set_parts[k] for k in sorted(self.set_parts))
            if len(data) == part["total"]:
                self.value = data
                self.log(f"value: {data.decode('utf-8', 'replace')!r}")
        elif msg_type == proto.MSG_EDIT_ACK:
            edit_id, rev, status = proto.parse_edit_ack(payload)
            self.edit_acks[edit_id] = (rev, status)

    def handshake(self, timeout=3.0):
        """Retries HELLO until WELCOME; returns the seconds it took."""
        hello = proto.hello_payload(caps=self.caps, name="usb_input.py",
                                    buttons_present=0x00FFFFFF, axes_present=0x3F)
        start = time.monotonic()
        while not self.welcome:
            try:
                self.send(proto.MSG_HELLO, hello)
            except TimeoutError:
                pass  # receiver not started yet (app starting, cable just plugged in)
            if self.welcome:
                break
            if time.monotonic() - start > timeout:
                raise TimeoutError("no WELCOME: is an app running, and is this firmware new enough?")
            time.sleep(HEARTBEAT)
        return time.monotonic() - start

    def heartbeat(self):
        if self.caps & proto.CAP_GAMEPAD:
            self.set_pad(*self.pad)
        else:
            self.send(proto.MSG_NOP)
        if not self.welcome:
            self.handshake()

    def set_pad(self, buttons, axes):
        self.pad = (buttons, axes)
        self.send(proto.MSG_INPUT_GAMEPAD, proto.gamepad_payload(buttons, **axes))

    def submit_field(self, field, text):
        self.txn = (self.txn + 1) & 0xFF
        for attempt in range(4):
            for chunk in proto.text_chunks(self.txn, field, text):
                self.send(proto.MSG_INPUT_TEXT, chunk)
            deadline = time.monotonic() + ACK_TIMEOUT
            while (self.txn, field) not in self.acks and time.monotonic() < deadline:
                self.link.request(b"")
            if (self.txn, field) in self.acks:
                return {0: "OK", 1: "INVALID", 2: "BUSY"}[self.acks.pop((self.txn, field))]
        return "no TEXT_ACK"

    def edit(self, text, flags=proto.EDIT_COMMIT):
        if not self.focus:
            return "no focused box on the badge"
        self.edit_id = (self.edit_id + 1) & 0xFFFF
        for attempt in range(4):
            for chunk in proto.edit_chunks(self.focus["rev"], self.edit_id, text, len(text), flags):
                self.send(proto.MSG_TEXT_EDIT, chunk)
            deadline = time.monotonic() + ACK_TIMEOUT
            while self.edit_id not in self.edit_acks and time.monotonic() < deadline:
                self.link.request(b"")
            if self.edit_id in self.edit_acks:
                return {0: "OK", 1: "INVALID", 2: "BUSY"}[self.edit_acks.pop(self.edit_id)[1]]
        return "no EDIT_ACK"

    def bye(self):
        if self.caps & proto.CAP_GAMEPAD:
            self.set_pad(0, {})
        self.send(proto.MSG_BYE, bytes([proto.BYE_NORMAL]))


def run_line(session, line):
    if line in ("/quit", "/exit"):
        return False
    if line.startswith("/pad"):
        session.set_pad(*parse_pad(line.split()[1:]))
    elif line.startswith("/tap"):
        session.set_pad(*parse_pad(line.split()[1:]))
        time.sleep(0.15)
        session.set_pad(0, {})
    elif line == "/release":
        session.set_pad(0, {})
    elif line == "/home":
        session.set_pad(1 << proto.BUTTONS["home"], {})
        time.sleep(0.15)
        session.set_pad(0, {})
    elif line == "/cancel":
        print(session.edit(session.value, proto.EDIT_CANCEL))
    elif line.startswith("/live "):
        text = line[6:].encode("utf-8")
        for end in range(1, len(text) + 1):
            try:
                text[:end].decode("utf-8")
            except UnicodeDecodeError:
                continue  # wait for the whole character
            print(session.edit(text[:end], 0))
    elif len(line) > 1 and line[0].isdigit() and line[1] == "=":
        print(session.submit_field(int(line[0]), line[2:].encode("utf-8")))
    elif line:
        print(session.edit(line.encode("utf-8")))
    return True


def demo(session):
    session.set_pad(1 << proto.BUTTONS["a"], {})
    time.sleep(0.15)
    session.set_pad(0, {})
    for step in range(-127, 128, 16):
        session.set_pad(0, {"lx": step})
        time.sleep(0.03)
    session.set_pad(0, {})


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="badge USB port (default: the only Espressif USB port)")
    parser.add_argument("--demo", action="store_true", help="tap A and sweep the left stick, then exit")
    parser.add_argument("--text-only", action="store_true", help="declare TEXT+FOCUS without GAMEPAD")
    args = parser.parse_args(argv)
    port = args.port
    if port is None:
        ports = eeot.usb_ports()
        if len(ports) != 1:
            parser.error("pass --port; matching ports: " + (", ".join(ports) or "none"))
        port = ports[0]
    caps = proto.CAP_TEXT | proto.CAP_FOCUS | (0 if args.text_only else proto.CAP_GAMEPAD)
    session = Session(lambda on_frame: Link(port, on_frame), caps)
    try:
        took = session.handshake()
        print(f"handshake {took * 1000:.0f} ms")
        if args.demo:
            demo(session)
            return 0
        lines = queue.Queue()
        threading.Thread(target=lambda: [lines.put(l.rstrip("\r\n")) for l in sys.stdin] + [lines.put(None)],
                         daemon=True).start()
        while True:
            try:
                line = lines.get(timeout=HEARTBEAT)
            except queue.Empty:
                session.heartbeat()
                continue
            if line is None or not run_line(session, line):
                return 0
    finally:
        try:
            session.bye()
        except Exception:
            pass
        session.link.close()


if __name__ == "__main__":
    sys.exit(main())

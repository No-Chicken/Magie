#!/usr/bin/env python3
"""Pretend to be a pogo gamepad over a 3.3 V USB-UART adapter wired to the badge.

Wiring: adapter TX -> badge RX (GPIO47), adapter RX -> badge TX (GPIO46), GND -> GND.
The adapter's idle-high TX is what the badge detects as "accessory present".
Leave the adapter's 5V off the pogo 5V pin unless you mean to charge the badge.

Modes:
  keys    arrows or WASD = d-pad, J = A, K = B, U = X, I = Y, Enter = START,
          Backspace = SELECT, H = HOME, Q = quit. A console cannot see key-up,
          so each key is a 150 ms tap (key repeat keeps it held). Windows only.
  script  handshake, tap every button, sweep the left stick, inject noise, go
          silent until the badge times out, then re-handshake. Exits non-zero
          if the badge never answers. Watch the badge log (svc_acc) alongside.
"""
import argparse
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "internal"))
import acc_proto as proto

try:
    import serial
except ImportError:
    sys.exit("pyserial not installed. Run: pip install pyserial")

B = {name: 1 << bit for name, bit in proto.BUTTONS.items()}
PRESENT = sum(B[name] for name in ("a", "b", "x", "y", "select", "start", "up", "down", "left", "right"))


def now_ms() -> int:
    return int(time.monotonic() * 1000)


class Emulator:
    def __init__(self, port, baud):
        self.serial = serial.Serial(port=None, baudrate=baud, timeout=0)
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.port = port
        self.serial.open()
        self.reader = proto.FrameReader()
        self.silent = False
        self.welcomes = self.host_states = self.byes = 0
        hello = proto.hello_payload(product_id=1, buttons_present=PRESENT, axes_present=0x03, name="PC Emulator")
        self.session = proto.DeviceSession(self.write, hello)

    def write(self, data: bytes):
        if not self.silent:
            self.serial.write(data)

    def set(self, buttons=0, lx=0, ly=0):
        self.session.set_input(now_ms(), proto.gamepad_payload(buttons, lx, ly))

    def tick(self):
        now = now_ms()
        for msg_type, _seq, payload in self.reader.feed(self.serial.read(self.serial.in_waiting)):
            if self.silent:
                continue
            if msg_type == proto.MSG_WELCOME:
                self.welcomes += 1
                print(f"WELCOME status={payload[0]} session={payload[2]}" if len(payload) == 4 else "bad WELCOME")
            elif msg_type == proto.MSG_HOST_STATE:
                self.host_states += 1
            elif msg_type == proto.MSG_BYE:
                self.byes += 1
                print(f"BYE reason={payload[0] if payload else '?'}")
            self.session.on_frame(now, msg_type, payload)
        self.session.tick(now)

    def run_for(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.tick()
            time.sleep(0.002)


def run_script(emu):
    emu.run_for(1.0)
    if not emu.session.active:
        print("FAIL: no WELCOME within 1 s (check wiring, 3.3 V level, 115200 baud)")
        return 1
    for name in ("a", "b", "x", "y", "select", "start", "up", "down", "left", "right", "home"):
        print(f"press {name}")
        emu.set(B[name])
        emu.run_for(0.15)
        emu.set(0)
        emu.run_for(0.1)
    print("sweep LX")
    for value in (-127, -64, 0, 64, 127, 0):
        emu.set(lx=value)
        emu.run_for(0.05)
    print("noise + half frame: link must survive")
    emu.serial.write(b"\x55\xaa\x13" + proto.wire(proto.frame(proto.MSG_INPUT_GAMEPAD, 0, proto.gamepad_payload()))[:5])
    emu.set(B["a"])
    emu.run_for(0.3)
    emu.set(0)
    emu.run_for(0.2)
    print("hold B, go silent 450 ms: badge releases B and waits; we get REHELLO on resume")
    emu.set(B["b"])
    emu.run_for(0.2)
    emu.silent = True
    emu.run_for(0.45)
    emu.silent = False
    emu.set(0)
    emu.run_for(0.5)
    print(f"active={emu.session.active} session={emu.session.session} welcomes={emu.welcomes} "
          f"host_states={emu.host_states} byes={emu.byes} bad={emu.reader.bad}")
    return 0 if emu.session.active and emu.host_states and emu.welcomes >= 2 else 1


def run_keys(emu):
    import msvcrt
    plain = {b"w": "up", b"s": "down", b"a": "left", b"d": "right", b"j": "a", b"k": "b",
             b"u": "x", b"i": "y", b"\r": "start", b"\x08": "select", b"h": "home"}
    arrows = {b"H": "up", b"P": "down", b"K": "left", b"M": "right"}
    print("keys mode, Q to quit")
    release_at = 0.0
    while True:
        emu.tick()
        if msvcrt.kbhit():
            key = msvcrt.getch()
            if key in (b"\xe0", b"\x00"):
                name = arrows.get(msvcrt.getch())
            elif key.lower() == b"q":
                return 0
            else:
                name = plain.get(key.lower())
            if name:
                emu.set(B[name])
                release_at = time.monotonic() + 0.15
        if release_at and time.monotonic() >= release_at:
            emu.set(0)
            release_at = 0.0
        time.sleep(0.002)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", required=True, help="USB-UART serial port, e.g. COM7")
    parser.add_argument("--baud", type=int, default=proto.UART_BAUD)
    parser.add_argument("mode", nargs="?", choices=("keys", "script"), default="keys")
    args = parser.parse_args()
    emu = Emulator(args.port, args.baud)
    try:
        return {"keys": run_keys, "script": run_script}[args.mode](emu)
    finally:
        emu.serial.close()


if __name__ == "__main__":
    sys.exit(main())

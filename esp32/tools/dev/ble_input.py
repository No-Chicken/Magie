#!/usr/bin/env python3
"""Send text to prompts published by a foreground Magie app over bonded BLE.

--focus acts as the phone editor for Level 9 focus input: it prints the badge's
focused box and value, sends each typed line as the whole new value (COMMIT),
"/live TEXT" types TEXT one character at a time, "/cancel" sends CANCEL.
"""
import argparse
import asyncio
import getpass
import math
import re
import sys
import warnings
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "internal"))
import acc_proto as proto

RX_UUID = "5377e416-0c9d-42a7-194b-5e8c71d23a6f"
TX_UUID = "5377e417-0c9d-42a7-194b-5e8c71d23a6f"
ACK_SECONDS = .300


def read_value(prompt):
    message = f"{prompt['label']} (field {prompt['field']}): "
    if prompt["secret"]:
        with warnings.catch_warnings():
            warnings.simplefilter("error", getpass.GetPassWarning)
            return getpass.getpass(message)
    return input(message)


def write_failure_reason(error):
    # WinRT includes the entire frame before the characteristic handle.
    message = str(error)
    _, _, detail = message.rpartition(" to characteristic ")
    match = re.fullmatch(r"[0-9A-Fa-f]{4}: Protocol Error 0x([0-9A-Fa-f]{2}): [^:\r\n]*", detail)
    if match:
        return f"ATT 0x{match[1].upper()}"
    for status in ("Access Denied", "Unreachable"):
        if detail.endswith(f": {status}"):
            return status
    if message == "Not connected" or isinstance(error, ConnectionError):
        return "disconnected"
    if isinstance(error, TimeoutError):
        return "timeout"
    return "transport error"


class Session:
    def __init__(self, client):
        self.client = client
        self.seq = self.txn = 0
        self.field_txns = [0] * proto.TEXT_FIELDS
        self.welcome = asyncio.get_running_loop().create_future()
        self.ack = None
        self.ack_field = None
        self.prompts = {}
        self.pending = set()
        self.changed = asyncio.Event()

    def notify(self, _, data):
        try:
            msg, _, payload = proto.decode(data)
            if msg == proto.MSG_WELCOME and len(payload) == 4 and not self.welcome.done():
                self.welcome.set_result(payload[0])
            elif msg == proto.MSG_TEXT_PROMPT and self.welcome.done():
                p = proto.parse_prompt(payload)
                field = p["field"]
                if p["max"]:
                    print(f"TEXT_PROMPT field={field} label={p['label']} max={p['max']} secret={p['secret']}")
                    self.prompts[field] = p
                    self.pending.add(field)
                else:
                    print(f"TEXT_PROMPT field={field} withdrawn")
                    self.prompts.pop(field, None)
                    self.pending.discard(field)
                self.changed.set()
            elif msg == proto.MSG_TEXT_ACK:
                txn, field, status = proto.parse_text_ack(payload)
                if (txn, field) == (self.txn, self.ack_field) and self.ack and not self.ack.done():
                    self.ack.set_result(status)
        except ValueError:
            return

    async def send(self, msg, payload):
        frame = proto.frame(msg, self.seq, payload)
        self.seq = (self.seq + 1) & 255
        try:
            await self.client.write_gatt_char(RX_UUID, frame, response=True)
            return
        except Exception as error:
            reason = write_failure_reason(error)
        # Raise outside the handler so the frame-bearing exception is not chained.
        operation = "HELLO"
        if msg == proto.MSG_INPUT_TEXT:
            operation = f"field {payload[1]}"
        elif msg == proto.MSG_TEXT_EDIT:
            operation = "TEXT_EDIT"
        raise RuntimeError(f"GATT write failed for {operation} ({reason})") from None

    async def submit(self, prompt, value):
        field = prompt["field"]
        raw = value.encode("utf-8")
        if len(raw) > prompt["max"]:
            raise ValueError(f"field {field} exceeds {prompt['max']} UTF-8 bytes")
        self.txn = (self.field_txns[field] + 1) & 255
        self.field_txns[field] = self.txn
        chunks = proto.text_chunks(self.txn, field, raw)
        self.ack = asyncio.get_running_loop().create_future()
        self.ack_field = field
        try:
            for _ in range(4):
                for chunk in chunks:
                    await self.send(proto.MSG_INPUT_TEXT, chunk)
                try:
                    status = await asyncio.wait_for(asyncio.shield(self.ack), ACK_SECONDS)
                except TimeoutError:
                    continue
                print(f"TEXT_ACK field={field} status={status}")
                if status != proto.TEXT_OK:
                    raise RuntimeError(f"field {field} rejected (status={status})")
                return
            raise TimeoutError(f"field {field} ACK timeout after 3 retries")
        finally:
            self.ack.cancel()
            self.ack = None
            self.ack_field = None


async def exchange(client, values, hold):
    session = Session(client)
    await client.start_notify(TX_UUID, session.notify)
    await session.send(proto.MSG_HELLO, proto.hello_payload(caps=proto.CAP_TEXT, name="PC Input"))
    status = await asyncio.wait_for(session.welcome, 3)
    if status != proto.WELCOME_OK:
        raise RuntimeError(f"WELCOME status={status}")
    if not session.pending:
        try:
            await asyncio.wait_for(session.changed.wait(), 3)
        except TimeoutError:
            raise TimeoutError("No TEXT_PROMPT from foreground app") from None
    # WELCOME is followed by zero to four separate notifications. Collect the
    # initial burst; subsequent updates and withdrawals stay live during entry.
    await asyncio.sleep(.1)
    loop = asyncio.get_running_loop()
    deadline = loop.time() + hold
    while client.is_connected:
        session.changed.clear()
        if session.pending:
            field = min(session.pending)
            session.pending.remove(field)
            prompt = session.prompts[field]
            value = values.pop(field) if field in values else await asyncio.to_thread(read_value, prompt)
            if not client.is_connected:
                raise ConnectionError("Disconnected during text entry")
            if session.prompts.get(field) is prompt:
                await session.submit(prompt, value)
                deadline = loop.time() + hold
            del value
            continue
        remaining = deadline - loop.time()
        if remaining <= 0:
            break
        try:
            await asyncio.wait_for(session.changed.wait(), min(.25, remaining))
        except TimeoutError:
            pass
    if session.pending and not client.is_connected:
        raise ConnectionError("Disconnected with unanswered text prompts")
    if values:
        raise ValueError("No matching prompt for supplied field(s): " + ", ".join(map(str, sorted(values))))


class FocusSession(Session):
    """Phone side of the focus protocol: last writer wins, ordered by rev."""

    def __init__(self, client):
        super().__init__(client)
        self.focus = None
        self.value = None
        self.rev = None
        self.edit_id = 0
        self.incoming = None
        self.edit_ack = None

    def notify(self, sender, data):
        try:
            msg, _, payload = proto.decode(data)
            if msg == proto.MSG_TEXT_FOCUS:
                f = proto.parse_focus(payload)
                self.focus = f if f["focused"] else None
                self.value = self.rev = self.incoming = None
                if self.edit_ack and not self.edit_ack.done():
                    self.edit_ack.set_result(None)
                self.edit_ack = None
                print(f"FOCUS {f['hint']!r} max={f['max']} secret={f['secret']} kind=0x{f['kind']:02x}"
                      if f["focused"] else "BLUR (badge left edit mode)")
                self.changed.set()
            elif msg == proto.MSG_TEXT_SET:
                self.receive_set(proto.parse_set(payload))
            elif msg == proto.MSG_EDIT_ACK:
                edit_id, rev, status = proto.parse_edit_ack(payload)
                if self.edit_ack and not self.edit_ack.done() and edit_id == self.edit_id:
                    if status == proto.TEXT_OK:
                        self.rev = rev
                    self.edit_ack.set_result((rev, status))
            else:
                super().notify(sender, data)
        except ValueError:
            return

    def receive_set(self, s):
        if (self.focus is None or s["rev"] == self.rev or
                (self.edit_ack and not self.edit_ack.done()) or
                s["masked"] != self.focus["secret"] or s["total"] > self.focus["max"]):
            return
        key = (s["rev"], s["total"], s["caret"])
        if s["masked"]:
            if s["offset"] or s["data"]:
                return
            self.value = None if s["total"] else b""
            shown = "*" * s["total"]
        else:
            if s["offset"] == 0:
                self.incoming = (key, bytearray())
            if self.incoming is None:
                return
            header, buf = self.incoming
            if header != key or s["offset"] != len(buf):
                self.incoming = None
                return
            buf.extend(s["data"])
            if len(buf) < s["total"]:
                return
            shown = buf.decode("utf-8")
            self.value = bytes(buf)
        self.incoming = None
        self.rev = s["rev"]
        print(f"SET rev={self.rev} value={shown!r} caret={s['caret']}")

    async def edit(self, text, flags=0):
        raw = text.encode("utf-8")
        focus = self.focus
        if focus is None:
            raise RuntimeError("badge has no focused text box")
        if len(raw) > focus["max"]:
            raise ValueError(f"value exceeds {focus['max']} UTF-8 bytes")
        self.edit_id = (self.edit_id + 1) & 0xFFFF
        self.incoming = None
        ack = self.edit_ack = asyncio.get_running_loop().create_future()
        try:
            chunks = proto.edit_chunks(focus["rev"], self.edit_id, raw, len(raw), flags)
            for _ in range(4):
                for chunk in chunks:
                    if self.focus is not focus:
                        return False
                    await self.send(proto.MSG_TEXT_EDIT, chunk)
                try:
                    result = await asyncio.wait_for(asyncio.shield(ack), ACK_SECONDS)
                except TimeoutError:
                    continue
                if self.focus is not focus:
                    return False
                rev, status = result
                if status == proto.TEXT_BUSY:
                    print("Badge no longer accepts edits for this focus.")
                    return False
                if status != proto.TEXT_OK:
                    raise RuntimeError(f"edit rejected (status={status})")
                if self.rev == rev:
                    self.value = None if focus["secret"] and raw else raw
                return True
            raise TimeoutError("EDIT_ACK timeout after 3 retries")
        finally:
            ack.cancel()
            if self.edit_ack is ack:
                self.edit_ack = None


def read_focus_line():
    # 切框通知可能在输入中途到达；整行都关闭终端回显。
    if sys.stdin.isatty():
        with warnings.catch_warnings():
            warnings.simplefilter("error", getpass.GetPassWarning)
            return getpass.getpass("Value (hidden): ")
    return sys.stdin.readline().rstrip("\r\n")


async def edit_focus_line(session, focus, line):
    if line == "/cancel":
        if session.value is None:
            print("Cannot send CANCEL without the current value.")
        else:
            await session.edit(session.value.decode("utf-8"), proto.EDIT_CANCEL)
    elif line.startswith("/live "):
        text = line[6:]
        for i in range(1, len(text) + 1):
            if session.focus is not focus or not await session.edit(text[:i]):
                return
            await asyncio.sleep(.05)
        if session.focus is focus:
            await session.edit(text, proto.EDIT_COMMIT)
    else:
        await session.edit(line, proto.EDIT_COMMIT)


async def focus_exchange(client, hold):
    session = FocusSession(client)
    await client.start_notify(TX_UUID, session.notify)
    await session.send(proto.MSG_HELLO, proto.hello_payload(caps=proto.CAP_TEXT | proto.CAP_FOCUS, name="PC Focus"))
    status = await asyncio.wait_for(session.welcome, 3)
    if status != proto.WELCOME_OK:
        raise RuntimeError(f"WELCOME status={status}")
    print("Type a line to replace the value and commit; /live TEXT, /cancel, empty line to quit.")
    while client.is_connected:
        focus = session.focus
        if focus is None:
            session.changed.clear()
            try:
                await asyncio.wait_for(session.changed.wait(), .25)
            except TimeoutError:
                pass
            continue
        line = await asyncio.to_thread(read_focus_line)
        if not line:
            break
        if session.focus is focus and client.is_connected:
            await edit_focus_line(session, focus, line)
        else:
            print("Focus changed during entry; discarded this line.")
        del line
    await asyncio.sleep(min(hold, 1))


async def wait_mtu(client):
    rx = client.services.get_characteristic(RX_UUID)
    if rx is None:
        raise RuntimeError("Input service unavailable. Open the input app on the badge.")
    # BlueZ can keep reporting MTU 23 even after negotiating a larger write size.
    deadline = asyncio.get_running_loop().time() + 3
    while client.mtu_size < 67 and rx.max_write_without_response_size < proto.FRAME_MAX:
        if not client.is_connected or asyncio.get_running_loop().time() >= deadline:
            raise RuntimeError("Input requires an ATT MTU of at least 67")
        await asyncio.sleep(.1)


def read_stdin_field(stream):
    line = stream.readline(proto.TEXT_MAX + 3)
    raw = line.removesuffix(b"\n").removesuffix(b"\r")
    if not line or len(raw) > proto.TEXT_MAX:
        raise ValueError("expected one UTF-8 line of up to 128 bytes on stdin")
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        raise ValueError("stdin field contains invalid UTF-8") from None


async def run(args):
    from bleak import BleakClient
    from ble_ota_proto import pair_for_transfer, resolve_address

    address = await resolve_address(args.address)
    if args.pair:
        await pair_for_transfer(address)
        await asyncio.to_thread(input, "Open the input app on the badge, then press Enter: ")
    async with BleakClient(address) as client:
        await wait_mtu(client)
        if args.focus:
            await focus_exchange(client, args.hold)
            return
        values = dict(args.field)
        if args.stdin_field is not None:
            values[args.stdin_field] = read_stdin_field(sys.stdin.buffer)
        await exchange(client, values, args.hold)


def parse_field(arg):
    field, sep, value = arg.partition("=")
    if not sep or field not in ("0", "1", "2", "3"):
        raise argparse.ArgumentTypeError("expected field number 0..3 followed by =value")
    return int(field), value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--address", help="BLE address (default: scan)")
    parser.add_argument("--pair", action="store_true", help="pair in the badge pairing window first")
    parser.add_argument("--field", type=parse_field, action="append", default=[], metavar="N=VALUE",
                        help="prefill a public field; enter secrets at the masked prompt")
    parser.add_argument("--stdin-field", type=int, choices=range(proto.TEXT_FIELDS), metavar="N",
                        help="read this field as one UTF-8 line from a private stdin pipe")
    parser.add_argument("--hold", type=float, default=10, help="seconds to stay connected after submission")
    parser.add_argument("--focus", action="store_true", help="Level 9 focus editor mode (acts as the phone)")
    args = parser.parse_args()
    if args.stdin_field is not None and (sys.stdin.isatty() or args.pair or args.stdin_field in dict(args.field)):
        parser.error("--stdin-field needs redirected stdin and a previously paired device; supply the field once")
    if not math.isfinite(args.hold) or args.hold < 0:
        parser.error("--hold must be a finite non-negative duration")
    try:
        asyncio.run(run(args))
    except (RuntimeError, ValueError, OSError, ImportError, getpass.GetPassWarning, EOFError) as exc:
        sys.exit(str(exc))


if __name__ == "__main__":
    main()

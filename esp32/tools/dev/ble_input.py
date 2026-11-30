#!/usr/bin/env python3
"""Send text to prompts published by a foreground Magie app over bonded BLE."""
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
        operation = f"field {payload[1]}" if msg == proto.MSG_INPUT_TEXT else "HELLO"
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

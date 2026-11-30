import io
import sys
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "dev"))
import ble_input
import acc_proto as proto


class FakeClient:
    def __init__(self, reject=False):
        self.frames = []
        self.reject = reject
        self.is_connected = True

    async def start_notify(self, _, callback):
        self.notify = lambda t, p: callback(None, proto.frame(t, 0, bytes(p)))

    async def write_gatt_char(self, uuid, data, response):
        self.frames.append(bytes(data))
        t, _, p = proto.decode(data)
        if t == proto.MSG_HELLO:
            self.notify(proto.MSG_WELCOME, [0, 0, 1, 0])
            self.notify(proto.MSG_TEXT_PROMPT, [1, 1, 64, 1, 75])
            self.notify(proto.MSG_TEXT_PROMPT, [0, 0, 32, 1, 78])
        elif t == proto.MSG_INPUT_TEXT and not self.reject:
            self.notify(proto.MSG_TEXT_ACK, [p[0], p[1], 0])


class ClientTests(unittest.IsolatedAsyncioTestCase):
    async def test_order_and_secret_output(self):
        client = FakeClient()
        output = io.StringIO()
        secret_fixture = "masked-fixture"
        with redirect_stdout(output), patch.object(ble_input.getpass, "getpass",
                                                  return_value=secret_fixture) as masked:
            await ble_input.exchange(client, {0: "demo"}, hold=0)
        masked.assert_called_once()
        frames = [proto.decode(f) for f in client.frames]
        self.assertEqual(frames[0][2][1], proto.CAP_TEXT)
        self.assertEqual([p[1] for _, _, p in frames[1:]], [0, 1])
        self.assertNotIn(secret_fixture, output.getvalue())
        self.assertIn("status=0", output.getvalue())

    async def test_disconnect_with_unanswered_prompt_is_failure(self):
        class EarlyDisconnect(FakeClient):
            async def write_gatt_char(self, uuid, data, response):
                await super().write_gatt_char(uuid, data, response)
                if proto.decode(data)[0] == proto.MSG_INPUT_TEXT:
                    self.is_connected = False

        with self.assertRaises(ConnectionError):
            await ble_input.exchange(EarlyDisconnect(), {0: "demo"}, hold=0)

    async def test_failed_secret_write_hides_frame_and_preserves_att_code(self):
        from bleak.exc import BleakError

        secret = "sentinel-test-value"

        class FailingWrite(FakeClient):
            async def write_gatt_char(self, uuid, data, response):
                if secret.encode() in data:
                    raise BleakError(f"Could not write value {data} to characteristic 003A: "
                                     "Protocol Error 0x05: Insufficient Authentication")
                await super().write_gatt_char(uuid, data, response)

        output = io.StringIO()
        with redirect_stdout(output), redirect_stderr(output), self.assertRaises(RuntimeError) as error:
            await ble_input.exchange(FailingWrite(), {0: "demo", 1: secret}, hold=0)
        self.assertEqual(str(error.exception), "GATT write failed for field 1 (ATT 0x05)")
        self.assertIsNone(error.exception.__cause__)
        self.assertIsNone(error.exception.__context__)
        self.assertNotIn(secret, output.getvalue())

    def test_private_stdin_field(self):
        self.assertEqual(ble_input.read_stdin_field(io.BytesIO(b"fixture\r\n")), "fixture")
        with self.assertRaises(ValueError):
            ble_input.read_stdin_field(io.BytesIO(b"x" * 129 + b"\n"))

    async def test_three_retries_use_one_txn(self):
        client = FakeClient(reject=True)
        with patch.object(ble_input, "ACK_SECONDS", .001), self.assertRaises(TimeoutError):
            await ble_input.exchange(client, {0: "demo", 1: "fixture"}, hold=0)
        chunks = [proto.decode(f)[2] for f in client.frames[1:]]
        self.assertEqual(len(chunks), 4)
        self.assertEqual(len(set(chunks)), 1)

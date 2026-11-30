import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import AsyncMock, Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'internal'))
import eedb_hil_pair as hil
import eedb_proto as proto


ADDRESS = 'DC:29:04:D0:70:5B'
TEST_KEY = bytes(range(32))


class HilPairTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.key = Path(temp.name) / 'fixture.key'
        self.key.write_bytes(TEST_KEY)
        self.bridge = Mock()
        self.bridge.json.return_value = {'firmware': '0.4.16-hil-dev', 'hil_ble_address': ADDRESS}
        self.bridge.call.return_value = (5).to_bytes(16, 'big')
        stack = contextlib.ExitStack()
        self.addCleanup(stack.close)
        self.discovery = stack.enter_context(patch.object(hil, 'discover', new_callable=AsyncMock))
        self.info = stack.enter_context(patch.object(hil, 'device_record', new_callable=AsyncMock))
        self.pair = stack.enter_context(patch.object(hil, 'windows_pair', new_callable=AsyncMock))
        self.unpaired = SimpleNamespace(pairing=SimpleNamespace(is_paired=False))
        self.paired = SimpleNamespace(pairing=SimpleNamespace(is_paired=True))
        self.info.side_effect = [self.unpaired, self.paired]

    async def test_fresh_proof_only_after_pin_request_and_durable_confirmation(self):
        async def conduct(address, *, pin_reader, device_information):
            self.discovery.assert_awaited_once_with(ADDRESS)
            self.bridge.call.assert_not_called()
            self.assertIs(device_information, self.unpaired)
            self.assertEqual(address, ADDRESS)
            self.assertEqual(await pin_reader(), '097206')
        self.pair.side_effect = conduct
        result = await hil.pair(self.bridge, ADDRESS.lower(), self.key)
        self.assertTrue(result['paired'])
        self.assertEqual(self.info.await_count, 2)
        self.bridge.call.assert_called_once_with(proto.HIL_PUBLIC_CHALLENGE)

    async def test_wrong_device_or_key_length_does_not_start_pairing(self):
        for version, address, size in [('0.4.16-dev', ADDRESS, 32), ('0.4.16-hil-dev', 'DC:29:04:D0:70:5C', 32),
                                       ('0.4.16-hil-dev', ADDRESS, 31), ('0.4.16-hil-dev', ADDRESS, 33)]:
            with self.subTest(version=version, address=address, size=size):
                self.bridge.json.return_value = {'firmware': version, 'hil_ble_address': address}
                self.key.write_bytes(b'x' * size)
                with self.assertRaises(ValueError):
                    await hil.pair(self.bridge, ADDRESS, self.key)
                self.pair.assert_not_awaited()
                self.bridge.call.assert_not_called()

    async def test_failed_host_confirmation_and_secret_bearing_error(self):
        self.info.side_effect = [self.unpaired, self.unpaired]
        with self.assertRaises(ValueError):
            await hil.pair(self.bridge, ADDRESS, self.key)
        self.info.side_effect = [self.unpaired]
        async def fail(address, *, pin_reader, device_information):
            raise RuntimeError('backend echoed ' + await pin_reader())
        self.pair.side_effect = fail
        stream = io.StringIO()
        with contextlib.redirect_stdout(stream), contextlib.redirect_stderr(stream), self.assertRaises(ValueError) as caught:
            await hil.pair(self.bridge, ADDRESS, self.key)
        self.assertNotIn('097206', str(caught.exception) + stream.getvalue())

    async def test_bad_challenge_and_existing_bond_do_not_claim_a_new_pairing(self):
        self.bridge.call.return_value = b'wrong size'
        async def request(address, *, pin_reader, device_information):
            await pin_reader()
        self.pair.side_effect = request
        with self.assertRaises(ValueError):
            await hil.pair(self.bridge, ADDRESS, self.key)
        self.info.side_effect = [self.paired]
        with self.assertRaises(ValueError):
            await hil.pair(self.bridge, ADDRESS, self.key)
        self.assertEqual(self.pair.await_count, 1)

    async def test_usb_challenge_is_retried_if_windows_prompt_arrives_first(self):
        self.bridge.call.side_effect = [proto.EedbError(proto.NOT_FOUND, proto.HIL_PUBLIC_CHALLENGE),
                                        (5).to_bytes(16, 'big')]
        async def conduct(address, *, pin_reader, device_information):
            self.assertEqual(await pin_reader(), '097206')
        self.pair.side_effect = conduct
        await hil.pair(self.bridge, ADDRESS, self.key)
        self.assertEqual(self.bridge.call.call_count, 2)

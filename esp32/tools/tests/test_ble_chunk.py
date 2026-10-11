"""Negotiated write size must settle before a transfer fixes its packet size."""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import AsyncMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'internal'))
import ble_ota_proto as proto


class ChunkTests(unittest.IsolatedAsyncioTestCase):
    def client(self, size, mtu=23):
        char = SimpleNamespace(max_write_without_response_size=size)
        services = SimpleNamespace(get_characteristic=lambda uuid: char)
        return SimpleNamespace(mtu_size=mtu, services=services, is_connected=True), char

    async def test_waits_for_late_negotiation(self):
        client, char = self.client(20)
        async def settle(delay):
            char.max_write_without_response_size = 514
            client.mtu_size = 517
        with patch.object(proto.asyncio, 'sleep', side_effect=settle) as sleep:
            self.assertEqual(await proto.fit_chunk(client, 480), 480)
            sleep.assert_awaited_once()

    async def test_characteristic_limit_overrides_backend_mtu(self):
        client, _ = self.client(244)
        self.assertEqual(await proto.fit_chunk(client, 480), 244)

    async def test_respects_smaller_requested_chunk(self):
        client, _ = self.client(514, 517)
        with patch.object(proto.asyncio, 'sleep', new=AsyncMock()) as sleep:
            self.assertEqual(await proto.fit_chunk(client, 244), 244)
            sleep.assert_not_awaited()

    async def test_timeout_preserves_legacy_twenty_byte_limit(self):
        client, _ = self.client(20)
        self.assertEqual(await proto.fit_chunk(client, 480, timeout=0), 20)

    async def test_disconnect_during_negotiation_is_reported(self):
        client, _ = self.client(20)
        client.is_connected = False
        with self.assertRaises(ConnectionError):
            await proto.fit_chunk(client, 480)

    async def test_invalid_requested_chunk_is_rejected(self):
        client, _ = self.client(514, 517)
        for size in (0, -1):
            with self.assertRaises(ValueError):
                await proto.fit_chunk(client, size)


if __name__ == '__main__':
    unittest.main()

"""Legacy senders must pair before any notify/write; existing bonds need no flag."""
import asyncio
import sys
import unittest
from pathlib import Path
from unittest.mock import AsyncMock, mock_open, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'internal'))
import ota_push
import assets_push
import ble_ota_proto


class PairingTests(unittest.TestCase):
    def test_ota_pairing_precedes_transfer_and_default_does_not_repair(self):
        events = []

        class Client:
            mtu_size = 517
            def __init__(self, address): self.address = address
            async def __aenter__(self): events.append('connect'); return self
            async def __aexit__(self, *args): pass
            async def start_notify(self, *args): events.append('notify')
            async def stop_notify(self, *args): pass

        async def pair(address):
            self.assertEqual(address, 'AA:BB'); events.append('pair')

        with patch('builtins.open', mock_open(read_data=b'signed fixture')):
            image = 'firmware.bin'
            for sender, invoke in (
                (ota_push, lambda flag: ota_push.push(str(image), 'AA:BB', 480, pair=flag)),
                (assets_push, lambda flag: assets_push.push([], 'image', 'AA:BB', 480, True, pair=flag)),
            ):
                with self.subTest(sender=sender.__name__), \
                     patch.object(sender, 'BleakClient', Client), \
                     patch.object(sender, 'pair_for_transfer', pair), \
                     patch.object(sender, 'transfer', new=AsyncMock(return_value=(True, 0, 14))), \
                     patch.object(assets_push, 'erase', new=AsyncMock(return_value=(True, 0, 0))):
                    events.clear(); asyncio.run(invoke(True))
                    self.assertEqual(events, ['pair', 'connect', 'notify'])
                    events.clear(); asyncio.run(invoke(False))
                    self.assertEqual(events, ['connect', 'notify'])

    def test_pair_failure_prevents_firmware_connection(self):
        with patch('builtins.open', mock_open(read_data=b'firmware')):
            image = 'firmware.bin'
            with patch.object(ota_push, 'pair_for_transfer', new=AsyncMock(side_effect=RuntimeError('PIN rejected'))), \
                 patch.object(ota_push, 'BleakClient') as connect:
                with self.assertRaisesRegex(RuntimeError, 'PIN rejected'):
                    asyncio.run(ota_push.push(str(image), 'AA:BB', 480, pair=True))
                connect.assert_not_called()

    def test_windows_pair_uses_authenticated_sdk_helper(self):
        import tinyrt_push
        with patch.object(sys, 'platform', 'win32'), \
             patch.object(tinyrt_push, 'windows_pair', new=AsyncMock()) as pair:
            asyncio.run(ble_ota_proto.pair_for_transfer('AA:BB'))
            pair.assert_awaited_once_with('AA:BB')


if __name__ == '__main__': unittest.main()

"""离线验证升级入口和共享传输测试钩子，不连接设备。"""
import asyncio
import importlib
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import ble_ota_proto as proto


class TransferTests(unittest.IsolatedAsyncioTestCase):
    async def test_abort_sends_abort_and_never_finish(self):
        mod = importlib.import_module('ble_transfer_test')
        packets = []
        class Client:
            async def write_gatt_char(self, uuid, data, response): packets.append((uuid, bytes(data)))
        class Waiter:
            async def wait_for(self, op): return True, 0, 32768
        import argparse
        args = argparse.Namespace(case='abort', at_percent=30, delay=0, timeout=1)
        hook = mod.make_block_hook(Client(), Waiter(), args)
        with self.assertRaises(mod.TestStopped):
            await proto.transfer(Client(), Waiter(), bytes(65536), 480, after_block=hook)
        self.assertEqual([data[0] for uuid,data in packets if uuid==proto.CTRL_UUID], [1,4,3])

    async def test_rejected_envelope_is_not_retried_or_committed(self):
        mod = importlib.import_module('ble_transfer_test')
        waiter = mod.TestAckWaiter()
        waiter.handle(None, bytearray(struct.pack('<BBHI',4,0,0x102,0)))
        with self.assertRaises(mod.DeviceRejected) as caught:
            await waiter.wait_for(4)
        self.assertEqual(caught.exception.err, 0x102)

    async def test_missing_touch_cancel_is_timeout_not_pass(self):
        mod = importlib.import_module('ble_transfer_test')
        import argparse
        class Client:
            is_connected = True
        args = argparse.Namespace(case='cancel', at_percent=30, delay=0, timeout=0.01)
        hook = mod.make_block_hook(Client(), None, args)
        with self.assertRaises(TimeoutError):
            await hook(32768, 65536)

    async def test_block_hook_can_stop_before_finish(self):
        """钩子遗漏或放在 FINISH 后会导致取消测试提交半途传输。"""
        packets = []
        class Client:
            async def write_gatt_char(self, uuid, data, response):
                packets.append((uuid, bytes(data)))
        class Waiter:
            async def wait_for(self, op):
                return True, 0, 32768
        class StopTest(Exception):
            pass
        async def stop(sent, total):
            self.assertEqual((sent, total), (32768, 65536))
            raise StopTest()
        with self.assertRaises(StopTest):
            await proto.transfer(Client(), Waiter(), bytes(65536), 480, after_block=stop)
        control = [data[0] for uuid, data in packets if uuid == proto.CTRL_UUID]
        self.assertEqual(control, [1, 4])

    async def test_normal_transfer_keeps_finish_and_target(self):
        packets = []
        class Client:
            async def write_gatt_char(self, uuid, data, response):
                packets.append((uuid, bytes(data)))
        class Waiter:
            async def wait_for(self, op): return True, 0, 5
        result = await proto.transfer(Client(), Waiter(), b'12345', 480, target=1)
        controls = [data for uuid, data in packets if uuid == proto.CTRL_UUID]
        self.assertEqual(controls[0], struct.pack('<BIB', 1, 5, 1))
        self.assertEqual(controls[-1], b'\x02')
        self.assertEqual(result, (True, 0, 5))


class UpdateTests(unittest.TestCase):
    def test_build_failure_never_pushes_stale_binary(self):
        mod = importlib.import_module('ble_update')
        import subprocess
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'build_utf8.bat').write_text('@exit /b 7\n', encoding='ascii')
            with patch.object(mod, 'ROOT', root), patch.object(
                    mod.subprocess, 'run', side_effect=subprocess.CalledProcessError(7, 'build')) as run:
                self.assertEqual(mod.main([]), 7)
                self.assertEqual(run.call_count, 1)
                self.assertEqual(run.call_args.args[0][-1], 'build')

    def test_scan_never_builds_or_pushes(self):
        mod = importlib.import_module('ble_update')
        with patch.object(mod.subprocess, 'run') as run:
            self.assertEqual(mod.main(['--scan']), 0)
            self.assertEqual(run.call_count, 1)
            self.assertEqual(Path(run.call_args.args[0][3]).name, 'ota_push.py')
            self.assertEqual(run.call_args.args[0][4:], ['--scan'])

    def test_skip_build_passes_explicit_target_and_signed_image(self):
        mod = importlib.import_module('ble_update')
        with patch.object(mod.subprocess, 'run') as run, patch.object(Path, 'is_file', return_value=True):
            self.assertEqual(mod.main(['--skip-build', '--address', 'AA:BB:CC:DD:EE:FF']), 0)
            args = run.call_args.args[0]
            self.assertEqual(Path(args[4]).name, 'eebadge.bin')
            self.assertEqual(args[5:], ['--address', 'AA:BB:CC:DD:EE:FF'])


if __name__ == '__main__':
    unittest.main()

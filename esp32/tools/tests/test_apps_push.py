"""User-facing package sender: reject bad input before opening Bluetooth."""
import asyncio
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import AsyncMock, patch

TOOLS=Path(__file__).resolve().parents[1]/'internal'
sys.path.insert(0,str(TOOLS))
spec=importlib.util.spec_from_file_location('apps_push',TOOLS/'apps_push.py')
sender=importlib.util.module_from_spec(spec)
spec.loader.exec_module(sender)

class AppPushTests(unittest.TestCase):
    def test_invalid_package_never_scans_or_pairs(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'bad.pkg';path.write_bytes(b'not a package')
            args=sender.parse_args([str(path)])
            with patch.object(sender,'select_address',new=AsyncMock()) as select:
                with self.assertRaises(ValueError):asyncio.run(sender.send(args))
                select.assert_not_called()
    def test_explicit_device_and_package_are_forwarded_to_sdk(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'demo.trpkg';path.write_bytes(b'validated by SDK')
            args=sender.parse_args([str(path),'--address','AA:BB','--no-pair'])
            with patch.object(sender.client.protocol,'package_info',return_value=b'') as verify, \
                 patch.object(sender.client,'run',new=AsyncMock()) as run:
                asyncio.run(sender.send(args))
                verify.assert_called_once_with(path.read_bytes())
                forwarded=run.call_args.args[0]
                self.assertEqual((forwarded.command,forwarded.address,forwarded.pair),('install','AA:BB',False))
    def test_scan_needs_no_package(self):
        args=sender.parse_args(['--scan'])
        with patch.object(sender.client,'run',new=AsyncMock()) as run:
            asyncio.run(sender.send(args));self.assertTrue(run.call_args.args[0].scan)
    def test_device_selection_never_guesses_between_badges(self):
        self.assertEqual(sender.choose_address([{'address':'AA','name':'Badge'}]),'AA')
        with self.assertRaisesRegex(RuntimeError,'--address'):
            sender.choose_address([{'address':'AA','name':'One'},{'address':'BB','name':'Two'}])
        with self.assertRaisesRegex(RuntimeError,'应用大厅'):
            sender.choose_address([])

if __name__=='__main__':unittest.main()

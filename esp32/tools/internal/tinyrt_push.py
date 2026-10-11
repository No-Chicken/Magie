#!/usr/bin/env python3
"""Compatibility entry point for the SDK's EEBadge BLE installer."""
import importlib.util
from pathlib import Path
_entry=Path(__file__).resolve().parents[2]/'tinyrt-sdk/tools/ble_install.py'
if not _entry.is_file():
    raise RuntimeError('TinyRT SDK missing: initialize esp32/tinyrt-sdk submodule')
_spec=importlib.util.spec_from_file_location('tinyrt_ble_install',_entry)
_sdk=importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_sdk)
# Keep the established callable entry points for bench tools and pairing tests.
windows_pair=_sdk.windows_pair
run=_sdk.run
protocol=_sdk.protocol
main=_sdk.main
if __name__=='__main__':raise SystemExit(main())

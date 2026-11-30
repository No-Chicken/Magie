"""Authenticate a MagieHIL BLE association using its physically attached USB bridge."""
import asyncio
import hmac
import re

import eedb_proto as proto
from tinyrt_push import windows_pair


async def discover(address):
    from bleak import BleakScanner

    def matches(device, advertisement):
        return device.address.upper() == address and advertisement.local_name == 'MagieHIL'

    if await BleakScanner.find_device_by_filter(matches, timeout=15) is None:
        raise ValueError('未发现该地址的 MagieHIL 广播，请在台架上打开配对窗口。')


async def device_record(address, *, wait_for_bond=False):
    from winrt.windows.devices.bluetooth import BluetoothAddressType, BluetoothLEDevice
    from winrt.windows.devices.enumeration import DeviceInformation, DeviceInformationKind

    selector = BluetoothLEDevice.get_device_selector_from_bluetooth_address_with_bluetooth_address_type(
        int(address.replace(':', ''), 16), BluetoothAddressType.RANDOM)
    for _ in range(12):
        records = await DeviceInformation.find_all_async_with_kind_aqs_filter_and_additional_properties(
            selector, [], DeviceInformationKind.ASSOCIATION_ENDPOINT)
        if len(records) > 1:
            raise ValueError('Windows 返回多个匹配记录，无法确认台架身份。')
        if len(records) == 1 and (not wait_for_bond or records[0].pairing.is_paired):
            return records[0]
        await asyncio.sleep(0.25)
    raise ValueError('Windows 未确认对应的台架设备记录或绑定状态。')


async def pair(bridge, address, key_file):
    address = address.upper()
    hello = bridge.json(proto.HELLO)
    if (not re.fullmatch(r'(?:[0-9A-F]{2}:){5}[0-9A-F]{2}', address)
            or int(address[:2], 16) & 0xc0 != 0xc0
            or not hello.get('firmware', '').endswith('-hil-dev')
            or hello.get('hil_ble_address') != address):
        raise ValueError('USB 设备必须是指定蓝牙地址对应的 HIL 固件。')
    key = bytearray(33)
    try:
        with key_file.open('rb') as source:
            if source.readinto(key) != 32:
                raise ValueError('台架密钥文件必须恰好包含 32 个原始字节。')
        del key[32:]
        await discover(address)
        record = await device_record(address)
        if record.pairing.is_paired:
            raise ValueError('Windows 已记录此台架的绑定。首次配对测试需要未绑定的台架。')
        bridge_lock = asyncio.Lock()

        async def proof():
            # The two OS callbacks can arrive in either order. Only the active
            # DISPLAY operation can return its fresh, public challenge.
            for _ in range(20):
                try:
                    async with bridge_lock:
                        challenge = await asyncio.to_thread(bridge.call, proto.HIL_PUBLIC_CHALLENGE)
                except proto.EedbError as exc:
                    if exc.status != proto.NOT_FOUND:
                        raise
                    await asyncio.sleep(0.1)
                    continue
                if len(challenge) != 16:
                    raise ValueError('台架返回的挑战长度不正确。')
                digest = hmac.digest(key, challenge, 'sha256')
                return f'{int.from_bytes(digest[:4], "big") % 1000000:06d}'
            raise ValueError('台架没有当前的配对挑战。')

        try:
            await asyncio.wait_for(windows_pair(address, pin_reader=proof, device_information=record), 120)
        except Exception as exc:
            # Only expose the SDK's enum status, never a PIN-handler/driver error.
            status = re.fullmatch(r'authenticated pairing failed: ([A-Z_]{3,40})', str(exc))
            if status:
                raise ValueError(f'Windows 台架配对失败（{status[1]}）。') from None
            raise ValueError('Windows 台架认证未完成，请核对绑定状态、配对窗口和单板密钥。') from None
        confirmed = await device_record(address, wait_for_bond=True)
        if not confirmed.pairing.is_paired:
            raise ValueError('Windows 未确认此台架已绑定。')
        return {'paired': True, 'address': address}
    finally:
        key[:] = bytes(len(key))

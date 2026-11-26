#!/usr/bin/env python3
"""在设备「固件升级」页通过 USB 配网或获取一次性局域网接收凭据。"""
import argparse
import getpass
import string
import struct

import _common

WIFI_PROFILE = 11


def profile(ssid, password):
    name = ssid.encode("utf-8")
    key = password.encode("utf-8")
    if not 1 <= len(name) <= 32 or b"\0" in name:
        raise ValueError("SSID 必须是 1 到 32 个 UTF-8 字节，且不含 NUL")
    if key and (b"\0" in key or not (8 <= len(key) <= 63 or
                (len(key) == 64 and all(c in string.hexdigits for c in password)))):
        raise ValueError("密码须为 8 到 63 字节或 64 位十六进制 PSK")
    return bytes([len(name), len(key)]) + name + key


def main():
    _common.utf8_console()
    ap = argparse.ArgumentParser(description=__doc__)
    action = ap.add_mutually_exclusive_group(required=True)
    action.add_argument("--ssid", help="2.4 GHz 网络名称")
    action.add_argument("--forget", action="store_true", help="清除保存的网络")
    action.add_argument("--offer", action="store_true", help="开启局域网固件接收并输出本次地址和密钥")
    ap.add_argument("--port", help="设备 USB 串口")
    args = ap.parse_args()
    if args.offer:
        from ota_wifi import usb_offer
        host, key = usb_offer(args.port)
        print(f"{host}\n{key.hex()}")
        return
    from ota_transport import USBTransport
    payload = b"" if args.forget else profile(args.ssid, getpass.getpass("Wi-Fi 密码（开放网络按回车）："))
    link = USBTransport(args.port)
    try:
        raw = link.request_payload(WIFI_PROFILE, payload, timeout=3, attempts=1)
        if len(raw) != 4:
            raise RuntimeError("固件不支持 USB 配网")
        error, = struct.unpack("<I", raw)
        if error:
            raise RuntimeError(f"设备拒绝配网（0x{error:x}），请打开固件升级页")
        print("配置已保存。")
    finally:
        link.close()


if __name__ == "__main__":
    try:
        main()
    except (ValueError, RuntimeError, OSError) as exc:
        raise SystemExit(str(exc))

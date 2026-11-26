"""通过物理 USB 获取局域网接收凭据，签名镜像仅经 TCP 传输。"""
import hashlib
import hmac
import ipaddress
import socket
import struct
import time


def usb_offer(port):
    from ota_transport import USBTransport
    link = USBTransport(port)
    try:
        deadline = time.monotonic() + 40
        while time.monotonic() < deadline:
            reply = link.request_payload(12, b'', timeout=5, attempts=2)
            if len(reply) not in (4, 52):
                raise RuntimeError('固件不支持通过 USB 获取 Wi-Fi 接收凭据')
            status, = struct.unpack_from('<I', reply)
            if status == 0x10c and len(reply) == 4:
                time.sleep(0.3)
                continue
            if status or len(reply) != 52:
                raise RuntimeError(f'设备拒绝 Wi-Fi 接收 (0x{status:x})，请检查网络配置并打开空闲的固件升级页')
            host = str(ipaddress.IPv4Address(reply[4:20].split(b'\0', 1)[0].decode('ascii')))
            return host, reply[20:]
        raise TimeoutError('等待设备联网超时，请检查网络配置并重新进入固件升级页')
    finally:
        link.close()


def _read_exact(sock, length):
    data = bytearray()
    while len(data) < length:
        part = sock.recv(length - len(data))
        if not part:
            raise ConnectionError('设备已断开，请查看固件升级页确认结果')
        data.extend(part)
    return bytes(data)


def _check_status(sock):
    status, = struct.unpack('>I', _read_exact(sock, 4))
    if status:
        raise RuntimeError(f'设备拒绝请求 (0x{status:x})，请核对接收密钥、接收状态和镜像签名')


def push_wifi(host, image, key, progress=None):
    if len(key) != 32:
        raise ValueError('Wi-Fi 接收密钥应为 32 字节')
    if not 0 < len(image) <= 0xffffffff:
        raise ValueError('固件长度无效')
    identity = struct.pack('>I', len(image)) + hashlib.sha256(image).digest()
    manifest = b'EEW1' + identity
    # 刚取得 DHCP 地址时，给局域网邻居发现和 TCP 重传留出时间。
    with socket.create_connection((host, 3232), timeout=20) as sock:
        sock.settimeout(120)  # 擦除备用槽或同步验签期间设备可能还未回复。
        sock.sendall(manifest + hmac.digest(key, manifest, 'sha256'))
        _check_status(sock)
        for offset in range(0, len(image), 32768):
            block = image[offset:offset + 32768]
            sock.sendall(block)
            if progress:
                progress(offset + len(block), len(image))
        _check_status(sock)
        receipt = _read_exact(sock, 32)
        if not hmac.compare_digest(receipt, hmac.digest(key, b'EEOK' + identity, 'sha256')):
            raise RuntimeError('设备完成回执校验失败，请在升级页确认结果')
    return len(image)

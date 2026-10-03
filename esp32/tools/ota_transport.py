"""USB firmware protocol. No BLE or serial imports until selected."""
import struct
import secrets
import time
import zlib
import json

MAGIC = b'EEOT'
VERSION = 1
BLOCK_MAX = 32768
PAYLOAD_MAX = BLOCK_MAX + 12
HEADER = struct.Struct('<4sBBII')
ACK = struct.Struct('<IIII')
QUERY, START, DATA, FINISH, CANCEL, STATUS, INFO = range(1, 8)


def encode_frame(kind, sequence, payload):
    if len(payload) > PAYLOAD_MAX:
        raise ValueError('frame too large')
    head = HEADER.pack(MAGIC, VERSION, kind, sequence, len(payload))
    return head + payload + struct.pack('<I', zlib.crc32(head[4:] + payload))


class FrameDecoder:
    def __init__(self): self.buffer = bytearray()
    def feed(self, data):
        self.buffer.extend(data)
        found = []
        while True:
            at = self.buffer.find(MAGIC)
            if at < 0:
                self.buffer[:] = self.buffer[-3:]
                break
            if at: del self.buffer[:at]
            if len(self.buffer) < HEADER.size: break
            _, version, kind, sequence, length = HEADER.unpack_from(self.buffer)
            if version != VERSION or length > PAYLOAD_MAX:
                del self.buffer[0]; continue
            size = HEADER.size + length + 4
            if len(self.buffer) < size: break
            crc, = struct.unpack_from('<I', self.buffer, size - 4)
            if zlib.crc32(self.buffer[4:size - 4]) != crc:
                del self.buffer[0]; continue
            found.append((kind, sequence, bytes(self.buffer[HEADER.size:size - 4])))
            del self.buffer[:size]
        return found


def transfer_image(request, image, progress=None):
    if not image: raise ValueError('镜像为空')
    session = 0
    try:
        nonce = secrets.randbits(32) or 1
        err, session, offset, state = request(START, struct.pack('<BII', 0, len(image), nonce))
        if err or not session: raise RuntimeError(f'设备拒绝开始: err=0x{err:04x}')
        if offset != 0: raise RuntimeError('设备存在未完成会话，请退出接收页后重试')
        for offset in range(0, len(image), BLOCK_MAX):
            block = image[offset:offset + BLOCK_MAX]
            payload = struct.pack('<III', session, offset, zlib.crc32(block)) + block
            err, token, received, state = request(DATA, payload)
            if err or token != session or received != offset + len(block):
                raise RuntimeError(f'设备拒绝数据: err=0x{err:04x}, offset={received}')
            if progress: progress(received, len(image))
        err, token, received, state = request(FINISH, struct.pack('<I', session))
        if err or token != session or received != len(image) or state != 2:
            raise RuntimeError(f'设备拒绝镜像: err=0x{err:04x}, received={received}')
        return received
    except BaseException:
        if session:
            try: request(CANCEL, struct.pack('<I', session))
            except Exception: pass
        raise


class USBTransport:
    def __init__(self, port=None):
        import serial
        if port is None:
            ports = usb_ports()
            if len(ports) != 1: raise RuntimeError('请用 --port 指定 USB 端口；匹配端口: ' + ', '.join(ports))
            port = ports[0]
        self.serial = serial.Serial(port=None, baudrate=115200, timeout=0.1, write_timeout=5)
        # 打开之前设置，避免默认控制线在打开/改值时触发复位。
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.port = port
        self.serial.open()
        self.sequence = 0
        self.decoder = FrameDecoder()
    def close(self): self.serial.close()
    def _send_frame(self, frame):
        deadline = time.monotonic() + 5
        sent = 0
        while sent < len(frame):
            remaining = deadline - time.monotonic()
            if remaining <= 0: raise TimeoutError('USB 帧发送超时')
            # write_timeout 只约束 write；Windows flush 的等待队列循环没有截止时间。
            # ACK 已证明帧被设备处理，无需 flush。每次短写沿原偏移续发。
            self.serial.write_timeout = remaining
            written = self.serial.write(frame[sent:])
            if not isinstance(written, int) or not 0 <= written <= len(frame) - sent:
                raise OSError('USB 返回非法写入长度')
            sent += written
            if written == 0: time.sleep(min(0.01, remaining))
    def request_payload(self, kind, payload):
        self.sequence = (self.sequence + 1) & 0xffffffff
        frame = encode_frame(kind, self.sequence, payload)
        for attempt in range(3):
            self._send_frame(frame)
            deadline = time.monotonic() + (3 if kind == FINISH else 12)
            while time.monotonic() < deadline:
                for rkind, seq, data in self.decoder.feed(self.serial.read(4096)):
                    if rkind == kind | 0x80 and seq == self.sequence:
                        return data
        raise TimeoutError('USB 确认超时，请核对设备选择 USB 通道并处于接收页')

    def request(self, kind, payload):
        data = self.request_payload(kind, payload)
        if len(data) != ACK.size: raise RuntimeError('USB response size mismatch')
        return ACK.unpack(data)
    def device_info(self):
        data = self.request_payload(INFO, b'')
        if len(data) < 4: raise ValueError('invalid device info response')
        error, = struct.unpack_from('<I', data)
        if error: raise RuntimeError(f'device info rejected: err=0x{error:04x}')
        value = json.loads(data[4:].decode('utf-8'))
        if not isinstance(value, dict) or value.get('schema') != 1:
            raise ValueError('unsupported device info schema')
        return value


def usb_ports():
    from serial.tools.list_ports import comports
    return [p.device for p in comports() if p.vid == 0x303a and p.pid == 0x1001]

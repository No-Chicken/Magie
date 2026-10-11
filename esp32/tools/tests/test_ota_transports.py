import subprocess
import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'internal'))
from ota_transport import FrameDecoder, encode_frame, transfer_image, USBTransport, ACK
from unittest.mock import patch


class ProtocolTests(unittest.TestCase):
    def test_fragmented_frames_logs_corrupt_and_concatenation(self):
        good = encode_frame(0x81, 42, b'confirmed')
        bad = bytearray(good); bad[-1] ^= 1
        decoder = FrameDecoder()
        stream = b'boot log\n' + bad + b'log\n' + good + good
        found = []
        for byte in stream:
            found.extend(decoder.feed(bytes([byte])))
        self.assertEqual(found, [(0x81, 42, b'confirmed')] * 2)

    def test_oversized_header_resynchronizes(self):
        import struct
        decoder = FrameDecoder()
        bad = b'EEOT' + struct.pack('<BBII', 1, 3, 5, 0xffffffff)
        self.assertEqual(decoder.feed(bad + encode_frame(1, 7, b'')), [(1, 7, b'')])

    def test_device_failure_never_reports_success_and_aborts(self):
        calls = []
        def request(kind, payload):
            calls.append(kind)
            if kind == 2: return (0, 123, 0, 1)
            if kind == 3: return (0, 123, 5, 1)
            if kind == 4: return (0x1502, 123, 5, 3)
            return (0, 123, 0, 0)
        with self.assertRaisesRegex(RuntimeError, '1502'):
            transfer_image(request, b'image')
        self.assertEqual(calls[-1], 5)

    def test_wifi_cli_is_removed(self):
        tools = str(Path(__file__).resolve().parents[1] / 'internal')
        code = "import sys;sys.modules['bleak']=None;sys.path.insert(0,sys.argv[1]);import ota_push;ota_push.main()"
        result = subprocess.run([sys.executable, '-c', code, tools, '--transport', 'wifi', '--scan'], capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 2)

    def test_usb_info_returns_json_without_ota_ack_unpack(self):
        class Serial:
            def write(self,data): return len(data)
            def read(self,size): return encode_frame(0x87,1,b'\0\0\0\0{"schema":1,"firmware_version":"0.1.0"}')
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        self.assertEqual(usb.device_info(),{"schema":1,"firmware_version":"0.1.0"})

    def test_usb_info_rejects_unsupported_schema(self):
        class Serial:
            def write(self,data): return len(data)
            def read(self,size): return encode_frame(0x87,1,b'\0\0\0\0{"schema":2}')
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        with self.assertRaisesRegex(ValueError,'schema'): usb.device_info()

    def test_usb_ignores_logs_and_wrong_sequence(self):
        class Serial:
            def write(self,data): return len(data)
            def flush(self): pass
            def read(self,size):
                return b'boot noise\n'+encode_frame(0x81,0,ACK.pack(0,0,32768,0))+encode_frame(0x81,1,ACK.pack(0,0,32768,0))
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        self.assertEqual(usb.request(1,b''),(0,0,32768,0))

    def test_usb_partial_writes_are_completed_without_unbounded_flush(self):
        class Serial:
            def __init__(self): self.sent=bytearray();self.calls=0
            def write(self,data):
                self.calls+=1
                accepted=min(3,len(data));self.sent.extend(data[:accepted]);return accepted
            def flush(self): raise AssertionError('flush is unbounded on native Windows USB')
            def read(self,size): return encode_frame(0x81,1,ACK.pack(0,0,32768,1))
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        self.assertEqual(usb.request(1,b''),(0,0,32768,1))
        self.assertEqual(usb.serial.sent,encode_frame(1,1,b''))
        self.assertGreater(usb.serial.calls,1)

    def test_usb_zero_write_has_total_deadline(self):
        class Serial:
            def write(self,data): return 0
            def flush(self): raise AssertionError('flush must not be called')
        usb=USBTransport.__new__(USBTransport);usb.serial=Serial()
        with patch('ota_transport.time.monotonic',side_effect=[0,0,6]), patch('ota_transport.time.sleep'):
            with self.assertRaisesRegex(TimeoutError,'发送超时'): usb._send_frame(b'frame')

    def test_usb_ack_timeout_retries_identical_frame_without_flush(self):
        class Serial:
            now=0
            def __init__(self): self.frames=[];self.reads=0
            def write(self,data): self.frames.append(bytes(data));return len(data)
            def flush(self): raise AssertionError('flush must not be called')
            def read(self,size):
                self.reads+=1
                if self.reads==1: self.now+=13;return b''
                return encode_frame(0x81,1,ACK.pack(0,0,32768,1))
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        with patch('ota_transport.time.monotonic',lambda: usb.serial.now):
            self.assertEqual(usb.request(1,b''),(0,0,32768,1))
        self.assertEqual(usb.serial.frames,[encode_frame(1,1,b'')]*2)

    def test_success_requires_matching_session_complete_length_and_state(self):
        for token,length,state in [(13,5,2),(12,4,2),(12,5,1)]:
            def request(kind,payload):
                if kind==2: return (0,12,0,1)
                if kind==3: return (0,12,5,1)
                return (0,token,length,state)
            with self.subTest(token=token,length=length,state=state), self.assertRaises(RuntimeError):
                transfer_image(request,b'image')


if __name__ == '__main__': unittest.main()

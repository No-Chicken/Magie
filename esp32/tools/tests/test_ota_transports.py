import subprocess
import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'internal'))
from ota_transport import FrameDecoder, encode_frame, transfer_image, USBTransport, ACK
from unittest.mock import patch


class AssetSpecTests(unittest.TestCase):
    def test_windows_drive_is_preserved_with_explicit_asset_name(self):
        import assets_push
        for spec, expected in (
            (r'C:\projects\Git_Projects\Magie\esp32\build\assets\sharingan.bank:sharingan',
             (r'C:\projects\Git_Projects\Magie\esp32\build\assets\sharingan.bank', 'sharingan', 1)),
            ('C:/assets/pic.bank:sunset', ('C:/assets/pic.bank', 'sunset', 1)),
            (r'C:\assets\pic.bank:sunset:anim', (r'C:\assets\pic.bank', 'sunset', 2)),
            (r'C:\assets\pic.bank::anim', (r'C:\assets\pic.bank', 'pic', 2)),
        ):
            with self.subTest(spec=spec):
                self.assertEqual(assets_push.parse_spec(spec, 'image'), expected)

    def test_relative_asset_specs_keep_names_and_kinds(self):
        import assets_push
        for spec, expected in (
            ('build/pic.bank', ('build/pic.bank', 'pic', 1)),
            ('build/pic.bank:sunset', ('build/pic.bank', 'sunset', 1)),
            ('build/pic.bank:x:anim', ('build/pic.bank', 'x', 2)),
            ('build/pic.bank::anim', ('build/pic.bank', 'pic', 2)),
        ):
            with self.subTest(spec=spec):
                self.assertEqual(assets_push.parse_spec(spec, 'image'), expected)

    def test_unknown_asset_kind_is_rejected(self):
        import assets_push
        with self.assertRaises(SystemExit):
            assets_push.parse_spec(r'C:\assets\pic.bank:sunset:video', 'image')


class ProtocolTests(unittest.TestCase):
    def test_usb_firmware_accepts_release_device_with_explicit_or_auto_port(self):
        import argparse
        import asyncio
        import json
        import ota_push
        from tempfile import TemporaryDirectory
        info = dict(schema=1, firmware='0.4.8', tinyrt='0.4.0', sdk='0.4.0', transports=['ble', 'usb'])
        with TemporaryDirectory() as directory:
            image = Path(directory) / 'signed.bin'
            image.write_bytes(b'image')
            for mode, port in [('usb', 'COM9'), ('auto', None)]:
                args = argparse.Namespace(transport=mode, port=port, address=None, pair=False,
                                          scan=False, info=False, image=str(image))
                with self.subTest(mode=mode), patch('ota_transport.USBTransport') as adapter, \
                     patch('ota_transport.usb_ports', return_value=['COM9']), \
                     patch('ota_transport.transfer_image', return_value=5) as send:
                    receiver = adapter.return_value
                    receiver.device_info.return_value = info
                    receiver.request_payload.return_value = bytes(4) + json.dumps(info).encode()
                    asyncio.run(ota_push.main_async(args))
                    adapter.assert_called_with('COM9')
                    send.assert_called_once()
                    self.assertEqual(send.call_args.args[:2], (receiver.request, b'image'))

    def test_usb_result_ack_only_after_matching_identity_arrives(self):
        import asyncio
        from ota_transport import USBApplicationLink, MANAGEMENT, RESULT_ACK
        identity=b'a'*68; result=identity+b'\x04\0\0\0'
        calls=[]
        class Link:
            def request_payload(self, kind, payload, **kwargs):
                calls.append((kind,payload))
                if kind==RESULT_ACK: raise TimeoutError('ACK lost after result received')
                return b'\0'*4+result
        link=USBApplicationLink('mock');link.link=Link()
        self.assertEqual(asyncio.run(link.management(0x12,identity)),result)
        self.assertEqual(calls,[(MANAGEMENT,b'\x12'+identity),(RESULT_ACK,result)])
        calls.clear()
        asyncio.run(link.management(0x12,b'b'*68))
        self.assertEqual(len(calls),1)

    def test_auto_requires_identity_and_rejects_ambiguous_usb(self):
        from ota_transport import resolve_transport
        import json
        class Link:
            def __init__(self, port): self.port=port
            def close(self): pass
            def request_payload(self, *_args, **kwargs):
                self_test.assertEqual(kwargs, {'timeout':1, 'attempts':1})
                value=[] if self.port=='OTHER' else dict(schema=1,firmware='1',tinyrt='1',sdk='1',transports=['usb'])
                return b'\0'*4+json.dumps(value).encode()
        self_test=self
        with patch('ota_transport.USBTransport', Link), patch('ota_transport.usb_ports', return_value=['OTHER','COM12']):
            self.assertEqual(resolve_transport('auto'), ('usb','COM12'))
            self.assertEqual(resolve_transport('auto',address='AA'), ('ble',None))
        with patch('ota_transport.USBTransport', Link), patch('ota_transport.usb_ports', return_value=['COM12','COM13']):
            with self.assertRaisesRegex(RuntimeError,'多台'): resolve_transport('auto')
        with patch('ota_transport.USBTransport', Link), patch('ota_transport.usb_ports', return_value=['OTHER']):
            self.assertEqual(resolve_transport('auto'), ('ble',None))

    def test_usb_targets_keep_same_session_validation(self):
        for target in (0,1,2):
            def request(kind, payload):
                if kind==2:
                    self.assertEqual(payload[0],target)
                    return (0,123,0,1)
                if kind==3: return (0,123,5,1)
                return (0,123,5,2)
            self.assertEqual(transfer_image(request,b'image',target=target),5)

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
            in_waiting = 0
            def write(self,data): return len(data)
            def read(self,size): return encode_frame(0x87,1,b'\0\0\0\0{"schema":1,"firmware_version":"0.1.0"}')
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        self.assertEqual(usb.device_info(),{"schema":1,"firmware_version":"0.1.0"})

    def test_usb_info_rejects_unsupported_schema(self):
        class Serial:
            in_waiting = 0
            def write(self,data): return len(data)
            def read(self,size): return encode_frame(0x87,1,b'\0\0\0\0{"schema":2}')
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        with self.assertRaisesRegex(ValueError,'schema'): usb.device_info()

    def test_usb_ignores_logs_and_wrong_sequence(self):
        class Serial:
            in_waiting = 0
            def write(self,data): return len(data)
            def flush(self): pass
            def read(self,size):
                return b'boot noise\n'+encode_frame(0x81,0,ACK.pack(0,0,32768,0))+encode_frame(0x81,1,ACK.pack(0,0,32768,0))
        usb=USBTransport.__new__(USBTransport)
        usb.serial=Serial();usb.sequence=0;usb.decoder=FrameDecoder()
        self.assertEqual(usb.request(1,b''),(0,0,32768,0))

    def test_usb_partial_writes_are_completed_without_unbounded_flush(self):
        class Serial:
            in_waiting = 0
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
            in_waiting = 0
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
        # 等不到回复时先补一个 INFO 把可能卡住的回复推出来，超时后再原样重发。
        self.assertEqual(usb.serial.frames,[encode_frame(1,1,b''),encode_frame(7,0x80000001,b''),encode_frame(1,1,b'')])

    def test_success_requires_matching_session_complete_length_and_state(self):
        for token,length,state in [(13,5,2),(12,4,2),(12,5,1)]:
            def request(kind,payload):
                if kind==2: return (0,12,0,1)
                if kind==3: return (0,12,5,1)
                return (0,token,length,state)
            with self.subTest(token=token,length=length,state=state), self.assertRaises(RuntimeError):
                transfer_image(request,b'image')


if __name__ == '__main__': unittest.main()

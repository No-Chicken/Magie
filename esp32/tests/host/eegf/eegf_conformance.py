"""Offline APP/FW byte conformance; imports the real firmware encoder."""
import ast
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import struct
import zlib

import numpy as np
from PIL import Image, ImageSequence

ROOT = Path(__file__).resolve().parents[4]
FIXTURES = ROOT / 'docs/protocols/fixtures/main-eegf'


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def parse(data):
    check(len(data) >= 64 and len(data) % 64 == 0, 'container alignment')
    magic, version, fmt, count, width, height, stride, maximum = struct.unpack_from('<4s6HI', data)
    check(magic == b'EEGF' and version == 2 and fmt in (1, 2), 'header')
    check(count and width and height and stride == width * 2, 'geometry')
    end = 20 + 10 * count
    payload = (end + 63) // 64 * 64
    check(payload <= len(data), 'complete directory')
    check(not any(data[end:payload]), 'directory padding')
    delays = struct.unpack_from(f'<{count}H', data, 20)
    offsets = struct.unpack_from(f'<{count}I', data, 20 + 2 * count)
    lengths = struct.unpack_from(f'<{count}I', data, 20 + 6 * count)
    check(max(lengths) == maximum, 'max encoded frame')
    cursor = 0
    decoded = []
    for offset, length in zip(offsets, lengths):
        check(offset == cursor and offset % 64 == 0 and 0 < length <= maximum, 'frame directory')
        tail = payload + offset + length
        padded = (tail + 63) // 64 * 64
        check(padded <= len(data), 'frame extent')
        check(not any(data[tail:padded]), 'frame padding')
        encoded = data[payload + offset:tail]
        if fmt == 2:
            raw = zlib.decompress(encoded)
            check(len(raw) == height * stride, 'decoded length')
            decoded.append(raw)
        else:
            with Image.open(io.BytesIO(encoded)) as image:
                check(image.format == 'JPEG' and image.size == (width, height), 'JPEG dimensions')
                image.load()
        cursor = padded - payload
    check(payload + cursor == len(data), 'canonical file extent')
    return delays, decoded


def main():
    provenance = json.loads(FIXTURES.with_suffix('.provenance.json').read_text(encoding='utf-8-sig'))
    for name, record in provenance['files'].items():
        data = (FIXTURES / name).read_bytes()
        check(len(data) == record['length'] and digest(data) == record['sha256'], f'copied source hash/length: {name}')
    manifest = json.loads((FIXTURES / 'manifest.json').read_text(encoding='utf-8'))
    check(manifest['sourceCommit'] == 'f2dce4122837a525c0b93ac95444d2370748e1f5', 'fixed main provenance')
    blobs = {}
    for name, record in manifest['fixtures'].items():
        data = (FIXTURES / name).read_bytes()
        check(len(data) == record['length'] and digest(data) == record['sha256'], f'hash/length: {name}')
        blobs[name] = data
    positives = [name for name in blobs if name.endswith('.eegf') and name not in manifest['negativeFixtures']]
    parsed = {name: parse(blobs[name]) for name in positives}
    for name in manifest['negativeFixtures']:
        try:
            parse(blobs[name])
        except (AssertionError, struct.error, zlib.error):
            pass
        else:
            raise AssertionError(f'canonical/decode validation accepted {name}')
    # These negative checks belong to full-file/decode validation, not native open.
    for name, indices in [('static-zlib.eegf', [0]), ('twoframe-zlib.eegf', [0, 1])]:
        for raw, index in zip(parsed[name][1], indices):
            expected = manifest['rawFrames'][f'frame{index}']
            check(len(raw) == expected['length'] and digest(raw) == expected['sha256'], f'RGB565 {name}')
    gif = manifest['sourceGif']
    check(list(parsed['source-compositing-zlib.eegf'][0]) == gif['durationsMs'], 'GIF durations')
    with Image.open(FIXTURES / gif['file']) as source:
        check([f.disposal_method for f in ImageSequence.Iterator(source)] == gif['disposal'], 'GIF disposal')
    for index, raw in enumerate(parsed['source-compositing-zlib.eegf'][1]):
        expected = gif['compositedRgb565'][f'frame{index}']
        check(len(raw) == expected['length'] and digest(raw) == expected['sha256'] and raw.hex() == expected['hex'], 'composited pixel oracle')
    spec = importlib.util.spec_from_file_location('firmware_eegf', ROOT / 'esp32/tools/internal/eegf.py')
    oracle = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(oracle)
    images = []
    for pixels in [[(255,0,0),(0,255,0),(0,0,255),(255,255,255)], [(0,0,0),(255,255,0),(0,255,255),(255,0,255)]]:
        image = Image.new('RGB', (2, 2))
        image.putdata(pixels)
        images.append(image)
    for name, frames, delays, fmt in [('static-zlib.eegf', images[:1], [100], 2), ('twoframe-zlib.eegf', images, [80,120], 2), ('twoframe-mjpeg.eegf', images, [80,120], 1)]:
        rebuilt, _ = oracle.build_bank([oracle.encode_frame(image, fmt) for image in frames], delays, 2, fmt)
        check(rebuilt == blobs[name], f'firmware byte oracle: {name}')
        check(tuple(delays) == parsed[name][0], f'durations: {name}')
    rebuilt, _ = oracle.bank_from_gif(FIXTURES / gif['file'], 2, 2)
    check(rebuilt == blobs['source-compositing-zlib.eegf'], 'firmware transparent GIF oracle')
    y, x = np.indices((466, 466), dtype=np.uint16)
    production = [np.stack(((x*7)&255,(y*11)&255,((x+y)*13)&255), axis=2), np.stack(((x^y)&255,(x*3+y*5)&255,(x*17-y*3)&255), axis=2)]
    frames = [Image.fromarray(a.astype(np.uint8)) for a in production]
    rebuilt, _ = oracle.build_bank([oracle.encode_frame(image, 2) for image in frames], [90,110], 466, 2)
    check(rebuilt == blobs['production-466-twoframe-zlib.eegf'], '466px oracle')
    for actual, image in zip(parsed['production-466-twoframe-zlib.eegf'][1], frames):
        check(digest(actual) == digest(oracle.to_rgb565(image)), '466px decoded pixel hash')
    for prefix, kind, character, bank in [('static', 1, '界', 'static-zlib.eegf'), ('animation', 2, '动', 'twoframe-zlib.eegf')]:
        env = blobs[prefix + '.eenv']
        expected = bytearray(64)
        expected[:4] = b'EENV'
        expected[4] = kind
        # APP preserves complete UTF-8 characters within main's 47-byte name field.
        name = (character * 15).encode('utf-8')
        check(env[8:56].split(b'\0', 1)[0].decode('utf-8') == character * 15, 'UTF-8-safe name')
        expected[8:8 + len(name)] = name
        check(env == expected, f'EENV kind/name/zero padding: {prefix}')
        check(blobs[prefix + '.asset'] == env + blobs[bank], f'asset concatenation: {prefix}')
    transcript = json.loads(blobs['animation-transfer.json'])
    # Read the real helper's literal constants without importing its BLE dependency.
    tree = ast.parse((ROOT / 'esp32/tools/internal/ble_ota_proto.py').read_text(encoding='utf-8'))
    constants = {}
    for node in tree.body:
        if isinstance(node, ast.Assign) and isinstance(node.value, ast.Constant):
            for target in node.targets:
                if isinstance(target, ast.Name):
                    constants[target.id] = node.value.value
    check({key: constants[key] for key in ('OP_START', 'OP_VERIFY', 'OP_FINISH', 'TARGET_ASSET', 'ACK_FORMAT')} ==
          dict(OP_START=1, OP_VERIFY=4, OP_FINISH=2, TARGET_ASSET=1, ACK_FORMAT='<BBHI'), 'current main BLE constants')
    payload = blobs[transcript['payloadFile']]
    length = len(payload)
    crc = zlib.crc32(payload) & 0xffffffff
    check(transcript['payloadLength'] == length and transcript['target'] == 1, 'asset target')
    check(bytes.fromhex(transcript['startHex']) == struct.pack('<BIB', 1, length, 1), 'START target 1')
    check(bytes.fromhex(transcript['verifyHex']) == struct.pack('<BII', 4, length, crc), 'VERIFY length/CRC32')
    check(transcript['blockCrc32'] == f'{crc:08x}' and transcript['finishHex'] == '02', 'CRC32/FINISH')
    for key, opcode, received in [('startAckHex',1,0),('verifyAckHex',4,length),('finishAckHex',2,length)]:
        check(bytes.fromhex(transcript[key]) == struct.pack('<BBHI', opcode, 1, 0, received), f'ACK {key}')
    print(f'EEGF_CONFORMANCE_OK source_hashes={len(provenance["files"])} manifest_hashes={len(blobs)} positive_banks={len(positives)} canonical_negative=3 oracle_banks=5 envelopes=2 assets=2 control_frames=6 device_access=0')


if __name__ == '__main__':
    main()

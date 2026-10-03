#!/usr/bin/env python3
"""Offline 16 MiB backup inspection/migration between exact 3/3.5 MiB OTA layouts.

No device access, flash writes, NVS export, signature authentication or image
decoding. Exported raw assets/packages may contain private user data: keep the
export directory and full backup local, outside version control. The report
contains hashes/metadata only. This tool never creates a merged flash image.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import zlib

FLASH_SIZE = 0x1000000
ASSET_SIZE = 0x500000
NEW_PACKAGE_SIZE = 0x3e0000
OLD_LAYOUT = [
    ('nvs', 1, 2, 0x9000, 0x4000), ('otadata', 1, 0, 0xd000, 0x2000),
    ('phy_init', 1, 1, 0xf000, 0x1000), ('ota_0', 0, 0x10, 0x10000, 0x300000),
    ('ota_1', 0, 0x11, 0x310000, 0x300000), ('storage', 1, 0x82, 0x610000, ASSET_SIZE),
    ('app_packages', 1, 6, 0xb10000, 0x4e0000), ('app_data', 1, 2, 0xff0000, 0x10000),
]
NEW_LAYOUT = [
    ('nvs', 1, 2, 0x9000, 0x4000), ('otadata', 1, 0, 0xd000, 0x2000),
    ('phy_init', 1, 1, 0xf000, 0x1000), ('ota_0', 0, 0x10, 0x10000, 0x380000),
    ('ota_1', 0, 0x11, 0x390000, 0x380000), ('storage', 1, 0x82, 0x710000, ASSET_SIZE),
    ('app_packages', 1, 6, 0xc10000, NEW_PACKAGE_SIZE), ('app_data', 1, 2, 0xff0000, 0x10000),
]
LAYOUTS = {'3-mib': OLD_LAYOUT, '3.5-mib': NEW_LAYOUT}


def require(condition, message):
    if not condition: raise ValueError(message)


def u32(b, offset): return struct.unpack_from('<I', b, offset)[0]
def sha256(b): return hashlib.sha256(b).hexdigest()
def erased(b): return b.count(255) == len(b)
def extent(size): return (size + 4095) & ~4095


def canonical(raw, label, encoding='ascii'):
    end = raw.find(b'\0')
    require(end > 0 and not any(raw[end:]), f'invalid {label} padding')
    try: return raw[:end].decode(encoding)
    except UnicodeError as exc: raise ValueError(f'invalid {label} encoding') from exc


def inspect_partition_table(table):
    require(len(table) in (3072, 4096), 'partition table must be 3072 or 4096 bytes')
    rows = []
    for at in range(0, 0xc00, 32):
        r = table[at:at + 32]
        if r[:2] == b'\xeb\xeb':
            require(r[2:16] == b'\xff' * 14, 'invalid partition MD5 marker')
            require(r[16:] == hashlib.md5(table[:at]).digest(), 'partition MD5 mismatch')
            require(erased(table[at + 32:]), 'partition table has trailing data')
            break
        require(r[:2] == b'\xaa\x50', 'missing partition entry/MD5')
        _, kind, sub, address, size, label, flags = struct.unpack('<HBBII16sI', r)
        require(flags == 0, 'partition flags unsupported')
        rows.append((canonical(label, 'partition label'), kind, sub, address, size))
    else: raise ValueError('missing partition MD5')
    require(rows == OLD_LAYOUT or rows == NEW_LAYOUT, 'unsupported exact partition layout')
    return rows


def inspect_assets(data):
    if erased(data[:1024]):
        return {'count': 0, 'high_watermark': 1024, 'referenced_bytes': 0, 'entries': []}
    magic, version, count, reserved = struct.unpack_from('<4sHHI', data)
    require(magic == b'EEAS' and version == 1 and count <= 16 and reserved == 0,
            'unrecognized asset directory')
    if count == 0:
        # No referenced extents can be truncated. Current firmware calls this a
        # bad table and erases sector 0 when deleting its last asset instead.
        return {'count': 0, 'high_watermark': 1024, 'referenced_bytes': 0, 'entries': [],
                'runtime_note': 'Current asset_store_open rejects count=0; no assets are referenced. Last-asset deletion normally erases the first 4096 bytes.'}
    entries = []
    for i in range(count):
        p = data[12 + 60 * i:72 + 60 * i]
        off, size, kind, flags = struct.unpack_from('<IIBB', p)
        name = canonical(p[10:58], 'asset name', 'utf-8')
        require(flags == 0 and p[58:60] == bytes(2) and kind in (1, 2), 'invalid asset record')
        require(off >= 1024 and off % 64 == 0 and size >= 20 and off <= ASSET_SIZE and
                size <= ASSET_SIZE - off, 'asset extent exceeds partition bounds')
        bank = data[off:off + size]
        require(bank[:4] == b'EEGF', 'asset bank magic mismatch')
        v, fmt, n, w, h, stride, max_enc = struct.unpack_from('<6HI', bank, 4)
        require(v == 2 and fmt in (1, 2) and n and w and h and stride >= 2 * w and max_enc,
                'invalid asset bank header')
        payload = (20 + 10 * n + 63) & ~63
        require(payload <= size, 'asset frame tables exceed bank')
        for frame in range(n):
            offset = u32(bank, 20 + 2 * n + 4 * frame)
            length = u32(bank, 20 + 6 * n + 4 * frame)
            require(0 < length <= max_enc and offset <= size - payload and
                    length <= size - payload - offset, 'asset frame exceeds bank bounds')
        entries.append({'name': name, 'kind': kind, 'offset': off, 'size': size,
                        'end': off + size, 'frames': n, 'sha256': sha256(bank)})
    ordered = sorted(entries, key=lambda e: e['offset'])
    require(all(a['end'] <= b['offset'] for a, b in zip(ordered, ordered[1:])),
            'overlapping asset extents')
    return {'count': count, 'high_watermark': max(e['end'] for e in entries),
            'referenced_bytes': sum(e['size'] for e in entries), 'entries': entries}


def decode_directory(raw, source_size):
    """Match structural validity rules of tinyrt_directory.c; no package checks."""
    require(raw[:8] == b'TRDIR001' and u32(raw, 8) == 1 and u32(raw, 12) <= 16 and
            struct.unpack_from('<Q', raw, 16)[0] > 0 and raw[24:32] == bytes(8) and
            u32(raw, 4092) == 0 and u32(raw, 4088) == zlib.crc32(raw[:4088]),
            'invalid directory header/CRC/commit')
    count = u32(raw, 12)
    require(erased(raw[32 + count * 80:4088]), 'invalid directory trailing padding')
    records = []
    for i in range(count):
        p = raw[32 + i * 80:112 + i * 80]
        name = canonical(p[:32], 'app ID')
        version, offset, size = struct.unpack_from('<III', p, 32)
        require(re.fullmatch(r'[a-z0-9._-]{1,31}', name) and version and
                0 < size <= 0x200000 and u32(p, 76) == 0 and offset >= 8192 and
                offset % 4096 == 0 and offset <= source_size and
                extent(size) <= source_size - offset, 'invalid directory package record bounds')
        record = {'app_id': name, 'version': version, 'offset': offset, 'size': size,
                  'extent_end': offset + extent(size), 'sha256': p[44:76].hex()}
        for other in records:
            require(name != other['app_id'] and not (offset < other['extent_end'] and
                    other['offset'] < record['extent_end']), 'overlapping/duplicate package records')
        records.append(record)
    return {'generation': struct.unpack_from('<Q', raw, 16)[0], 'records': records}


def inspect_packages(data, target_size=NEW_PACKAGE_SIZE):
    candidates = []
    pages = []
    for sector in range(2):
        raw = data[4096 * sector:4096 * (sector + 1)]
        # Runtime rejects a committed, CRC-valid unknown TRDIR format even if
        # another page is valid; ordinary corrupt/uncommitted pages may fall back.
        committed_crc = u32(raw, 4092) == 0 and u32(raw, 4088) == zlib.crc32(raw[:4088])
        require(not (raw[:5] == b'TRDIR' and committed_crc and
                     (raw[:8] != b'TRDIR001' or u32(raw, 8) != 1)),
                'unsupported committed directory format')
        try: decoded = decode_directory(raw, len(data))
        except ValueError as exc:
            pages.append({'sector': sector, 'valid': False, 'reason': str(exc)})
            continue
        decoded['sector'] = sector
        # Preserve every structurally valid historical page, not just the latest.
        for record in decoded['records']:
            require(record['extent_end'] <= target_size,
                    'valid package extent exceeds new capacity')
            body = data[record['offset']:record['offset'] + record['size']]
            require(body[:8] == b'TRPKG001', 'package magic mismatch')
            require(sha256(body) == record['sha256'], 'package SHA-256 mismatch')
        candidates.append(decoded)
        pages.append({'sector': sector, 'valid': True, 'generation': decoded['generation'],
                      'records': decoded['records']})
    if len(candidates) == 2 and candidates[0]['generation'] == candidates[1]['generation']:
        require(candidates[0]['records'] == candidates[1]['records'], 'same-generation directory conflict')
    if not candidates:
        # Match runtime's recoverable partially programmed initial directory.
        expected = bytearray(b'\xff' * 4096)
        struct.pack_into('<8sIIQ8s', expected, 0, b'TRDIR001', 1, 0, 1, bytes(8))
        struct.pack_into('<II', expected, 4088, zlib.crc32(expected[:4088]), 0)
        require(all((a & e) == e for a, e in zip(data[:4096], expected)) and erased(data[4096:]),
                'unrecognized nonblank package store')
        selected = {'sector': None, 'generation': 0, 'records': []}
    else:
        selected = max(candidates, key=lambda c: (c['generation'], -c['sector']))
    records = selected['records']
    allocated = sum(r['extent_end'] - r['offset'] for r in records)
    cursor, largest = 8192, 0
    for r in sorted(records, key=lambda r: r['offset']):
        largest = max(largest, r['offset'] - cursor)
        cursor = r['extent_end']
    largest = max(largest, target_size - cursor)
    return {'count': len(records), 'selected_sector': selected['sector'],
            'generation': selected['generation'], 'valid_sectors': [c['sector'] for c in candidates],
            'high_watermark': max([8192] + [r['extent_end'] for r in records]),
            'all_valid_high_watermark': max([8192] + [r['extent_end'] for c in candidates for r in c['records']]),
            'allocated_bytes': allocated, 'new_data_bytes': target_size - 8192,
            'new_free_bytes': target_size - 8192 - allocated,
            'new_largest_free_bytes': largest,
            'records': records, 'directories': pages}


def exported_partition(data, entry):
    start = entry['source_address']
    preserved = min(entry['source_size'], entry['size'])
    return bytes(data[start:start + preserved]) + b'\xff' * (entry['size'] - preserved)


def inspect_backup(data, target_layout='3.5-mib'):
    require(len(data) == FLASH_SIZE, 'backup must be exactly 16 MiB')
    require(target_layout in LAYOUTS, 'unsupported target layout')
    target_rows = {r[0]: r for r in LAYOUTS[target_layout]}
    layout = inspect_partition_table(data[0x8000:0x9000])
    rows = {r[0]: r for r in layout}
    asset_base, package_base = rows['storage'][3], rows['app_packages'][3]
    assets = data[asset_base:asset_base + ASSET_SIZE]
    packages = data[package_base:package_base + rows['app_packages'][4]]
    exports = []
    for label, filename in (('storage', 'storage.bin'), ('app_packages', 'app_packages.bin')):
        entry = {'file': filename, 'source_address': rows[label][3],
                 'source_size': rows[label][4], 'destination_address': target_rows[label][3],
                 'size': target_rows[label][4],
                 'padding_bytes': max(0, target_rows[label][4] - rows[label][4])}
        entry['sha256'] = sha256(exported_partition(data, entry))
        exports.append(entry)
    return {'backup_bytes': len(data), 'backup_sha256': sha256(data),
            'source_layout': '3-mib' if layout == OLD_LAYOUT else '3.5-mib',
            'target_layout': target_layout,
            'partition_table_md5_verified': True,
            'sensitive_exports': True,
            'notice': 'Raw assets/packages may contain private user data. Keep backup and exports local; do not commit. No NVS contents are exported.',
            'limitations': 'Metadata, bounds and package hashes checked; package signatures and asset pixels are not authenticated/decoded. No hardware access.',
            'assets': inspect_assets(assets), 'packages': inspect_packages(packages, target_rows['app_packages'][4]),
            'exports': exports,
            'preserve_in_place': [{'label': 'nvs', 'address': 0x9000, 'size': 0x4000},
                                  {'label': 'app_data', 'address': 0xff0000, 'size': 0x10000}],
            'deployment_note': 'OTA slots/otadata/partition table must be deployed coherently by a separately authorized hardware procedure; old firmware is not a compatible new-layout rollback image.'}


def export_backup(source, destination, new_partition_table=None, target_layout='3.5-mib'):
    source, destination = Path(source), Path(destination)
    require(source.stat().st_size == FLASH_SIZE, 'backup must be exactly 16 MiB')
    data = source.read_bytes()
    report = inspect_backup(data, target_layout)
    if new_partition_table is not None:
        destination_table = Path(new_partition_table).read_bytes()
        require(inspect_partition_table(destination_table) == LAYOUTS[target_layout],
                'destination partition table must match target layout')
        report['destination_partition_table_sha256'] = sha256(destination_table)
    # mkdir is exclusive: no existing directory, symlink or file may be reused.
    destination.mkdir(parents=False, exist_ok=False)
    for entry in report['exports']:
        with (destination / entry['file']).open('xb') as output:
            output.write(exported_partition(data, entry))
    with (destination / 'report.json').open('x', encoding='utf-8') as output:
        json.dump(report, output, ensure_ascii=False, indent=2)
        output.write('\n')
    return report


def main():
    if hasattr(sys.stdout, 'reconfigure'): sys.stdout.reconfigure(encoding='utf-8')
    if hasattr(sys.stderr, 'reconfigure'): sys.stderr.reconfigure(encoding='utf-8')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    parser.add_argument('--new-partition-table', type=Path)
    parser.add_argument('--target-layout', choices=tuple(LAYOUTS), default='3.5-mib',
                        help='Destination OTA slot size (default: 3.5-mib)')
    parser.add_argument('--export-dir', type=Path, help='New directory only; exported raw files are sensitive')
    args = parser.parse_args()
    try:
        if args.export_dir:
            report = export_backup(args.backup, args.export_dir, args.new_partition_table, args.target_layout)
        else:
            require(args.backup.stat().st_size == FLASH_SIZE, 'backup must be exactly 16 MiB')
            report = inspect_backup(args.backup.read_bytes(), args.target_layout)
            if args.new_partition_table:
                require(inspect_partition_table(args.new_partition_table.read_bytes()) == LAYOUTS[args.target_layout],
                        'destination partition table must match target layout')
        print(json.dumps(report, ensure_ascii=False, indent=2))
    except (OSError, ValueError) as exc:
        print(f'Migration rejected: {exc}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__': sys.exit(main())

#!/usr/bin/env python3
"""Flash a pack_assets.py image into the "storage" partition, magic last.

This writes an "EEAS" directory image (table + several banks) and takes the
extra care that a directory needs: the 4 magic bytes must reach flash AFTER
everything they vouch for.

Why that ordering is worth two passes: asset_store_open() decides "are there
assets here" from the magic alone. It cannot tell a complete image from one
whose payload is half written, because the missing bytes are still inside the
partition -- the same blind spot gif_bank_open() has, one level up. So the
magic is the commit point, and esptool writing front to back would put it down
first, i.e. exactly backwards.

The two passes:

  1. the whole image with the magic zeroed
  2. just the first 4 KiB sector, with the real magic

The directory journal record is erased before pass 1. The device stays in
download mode between commands. Pass 2 rewrites the table and the payload
that shares sector 0, since the erase granularity is a sector. If pass 2 is
interrupted, re-run the flash command to write the complete sector.

The absolute flash address comes from the build's partition-table.bin when
--partition-table is given (tools/flash_all.py does this), otherwise from the
partition CSV for --chip -- the CSV allows blank offset columns, so a constant
here would rot the first time an earlier partition changes size.

Usage:
    python tools/cli/assets.py pack --out build/assets.bin \\
        --image assets/demo/demopic1.png --anim assets/demo/dog1.gif
    python tools/cli/assets.py flash --chip esp32s31 --port COM11 build/assets.bin

    # back to "no assets", without waiting for a full-partition erase
    python tools/cli/assets.py flash --chip esp32s31 --port COM11 --erase
"""
import argparse
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ESP32 = HERE
while not os.path.isdir(os.path.join(ESP32, 'partitions')) and os.path.dirname(ESP32) != ESP32:
    ESP32 = os.path.dirname(ESP32)
CSVS = {
    'esp32s31': os.path.join(ESP32, 'partitions', 'partitions_16mb_s31.csv'),
}
# Blank CSV offsets follow the previous entry: app partitions align to 64 KiB,
# data partitions to 4 KiB; the first data partition starts at 0x9000.
ALIGN_APP = 0x10000
ALIGN_DATA = 0x1000

SECTOR = 0x1000
HDR_SIZE = 1024
MAGIC = b'EEAS'
# The last 8 KiB of the partition hold the firmware's directory journal
# (components/asset_store/README.md). An image must stop before it, and the
# journal record (last sector) is cleared before writing: a stale committed
# record would otherwise be replayed over this image on the next boot.
JOURNAL = 2 * SECTOR


def parse_size(s):
    s = s.strip()
    if s.endswith(('K', 'k')):
        return int(s[:-1], 0) * 1024
    if s.endswith(('M', 'm')):
        return int(s[:-1], 0) * 1024 * 1024
    return int(s, 0)


def find_partition_csv(csv_path, name):
    """Return (offset, size) of a named partition, resolving blank offsets."""
    cursor = 0x9000
    with open(csv_path, encoding='utf-8') as f:
        for line in f:
            line = line.split('#', 1)[0].strip()
            if not line:
                continue
            cols = [c.strip() for c in line.split(',')]
            if len(cols) < 5 or cols[0].lower() == 'name':
                continue
            pname, ptype, _sub, poff, psize = cols[:5]
            align = ALIGN_APP if ptype == 'app' else ALIGN_DATA
            off = parse_size(poff) if poff else (cursor + align - 1) // align * align
            size = parse_size(psize)
            if pname == name:
                return off, size
            cursor = off + size
    raise SystemExit(f'partition "{name}" not found in {csv_path}')


def find_partition_bin(table_path, name):
    """Read a compiled ESP-IDF partition table (32-byte entries, magic AA 50)."""
    with open(table_path, 'rb') as f:
        data = f.read()
    for i in range(0, len(data) - 31, 32):
        entry = data[i:i + 32]
        if entry[:2] != b'\xaa\x50':
            break
        offset, size = struct.unpack_from('<II', entry, 4)
        label = entry[12:28].split(b'\0', 1)[0].decode('ascii', 'replace')
        if label == name:
            return offset, size
    raise SystemExit(f'partition "{name}" not found in {table_path}')


CHIP = 'esp32s31'
PYTHON = sys.executable


def esptool(port, baud, *args, before='default-reset', after='hard-reset'):
    cmd = [PYTHON, '-m', 'esptool', '--chip', CHIP,
           '--port', port, '--baud', baud, '--before', before, '--after', after]
    cmd.append('--no-stub')  # S31 board notes: flash without the stub loader
    cmd += args
    print('+ ' + ' '.join(cmd))
    return subprocess.call(cmd)


def main(argv=None):
    global CHIP, PYTHON
    ap = argparse.ArgumentParser()
    ap.add_argument('image', nargs='?', help='output of pack_assets.py')
    ap.add_argument('--chip', choices=sorted(CSVS), default='esp32s31')
    ap.add_argument('--partition-table', help='build/partition_table/partition-table.bin; overrides the CSV')
    ap.add_argument('--port', required=True)
    ap.add_argument('--baud', default='921600')
    ap.add_argument('--erase', action='store_true',
                    help='blank the directory sector so the device reports '
                         '"no assets" -- the factory state')
    ap.add_argument('--python', default=sys.executable, help='Python with esptool installed')
    args = ap.parse_args(argv)
    CHIP = args.chip
    PYTHON = args.python

    if args.partition_table:
        part_off, part_size = find_partition_bin(args.partition_table, 'storage')
    else:
        part_off, part_size = find_partition_csv(CSVS[args.chip], 'storage')

    if args.erase:
        if args.image:
            raise SystemExit('--erase takes no image argument')
        print(f'storage @ 0x{part_off:x}: clearing the journal, then the asset table')
        rc = esptool(args.port, args.baud, 'erase-region',
                     hex(part_off + part_size - SECTOR), hex(SECTOR), after='no-reset')
        if rc != 0:
            return rc
        return esptool(args.port, args.baud,
                       'erase-region', hex(part_off), hex(SECTOR), before='no-reset')

    if not args.image:
        raise SystemExit('need an image file (or --erase)')

    with open(args.image, 'rb') as f:
        image = bytearray(f.read())

    if image[0:4] != MAGIC:
        raise SystemExit(f'{args.image}: not an EEAS image (magic {bytes(image[0:4])!r})')
    if len(image) < HDR_SIZE:
        raise SystemExit(f'{args.image}: {len(image)} B is shorter than the table')
    if len(image) > part_size - JOURNAL:
        raise SystemExit(f'{args.image}: {len(image)} B > storage partition {part_size} B '
                         f'minus the {JOURNAL // 1024} KiB directory journal')

    print(f'storage @ 0x{part_off:x} size {part_size/1024/1024:.1f} MiB')
    print(f'  image {len(image)/1024:.1f} KiB '
          f'({100.0*len(image)/part_size:.1f}% of the partition)')

    tmp = os.path.join(os.path.dirname(os.path.abspath(args.image)),
                       '_assets_nomagic.bin')
    headless = bytearray(image)
    headless[0:4] = b'\x00\x00\x00\x00'
    with open(tmp, 'wb') as f:
        f.write(headless)

    print('clearing the directory journal record')
    rc = esptool(args.port, args.baud, 'erase-region',
                 hex(part_off + part_size - SECTOR), hex(SECTOR), after='no-reset')
    if rc != 0:
        return rc

    print('pass 1/2: payload, magic withheld')
    rc = esptool(args.port, args.baud, 'write-flash', hex(part_off), tmp,
                 before='no-reset', after='no-reset')
    if rc != 0:
        return rc

    # Pass 2 must be a whole sector's worth or esptool's erase would clip
    # payload it is not rewriting. 0xFF is erased flash, so padding a short
    # image with it costs nothing.
    sec = os.path.join(os.path.dirname(os.path.abspath(args.image)),
                       '_assets_sector0.bin')
    head = bytes(image[:SECTOR]) + b'\xff' * max(0, SECTOR - len(image))
    with open(sec, 'wb') as f:
        f.write(head)

    print('pass 2/2: sector 0 with the magic -- this is the commit')
    rc = esptool(args.port, args.baud, 'write-flash', hex(part_off), sec, before='no-reset')
    if rc != 0:
        print('!! sector 0 write did not complete. Re-run to finish.')
    return rc


if __name__ == '__main__':
    sys.exit(main())

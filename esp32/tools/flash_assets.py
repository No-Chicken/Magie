#!/usr/bin/env python3
"""Flash a pack_assets.py image into the "storage" partition, magic last.

Companion to flash_gif_banks.py, which writes one bare EEGF bank at offset 0.
This one writes an "EEAS" directory image (table + several banks) and takes the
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

Pass 2 rewrites the table plus the ~3 KiB of payload that shares sector 0
(erase granularity is a sector, so it cannot write less). Those bytes are
identical to what pass 1 wrote, so the rewrite is a no-op in content while
still making the magic the last thing to land. Interrupt pass 2 and sector 0
is left erased: no magic, "factory state", which the firmware already handles.

The absolute flash address comes from parsing the partition CSV, same as
flash_gif_banks.py -- the CSV allows blank offset columns, so a constant here
would rot the first time an earlier partition changes size.

Usage:
    python tools/pack_assets.py --out build/assets.bin \\
        --image assets/demopic1.png --image assets/demopic2.png \\
        --image assets/demopic3.png --anim assets/dog1.gif
    python tools/flash_assets.py --port COM12 build/assets.bin

    # back to "no assets", without waiting for a full-partition (11 MB) erase
    python tools/flash_assets.py --port COM12 --erase
"""
import argparse
import os
import subprocess
import sys

from flash_gif_banks import find_partition

SECTOR = 0x1000
HDR_SIZE = 1024
MAGIC = b'EEAS'


def esptool(port, baud, *args):
    cmd = [sys.executable, '-m', 'esptool', '--chip', 'esp32s3',
           '--port', port, '--baud', baud, *args]
    print('+ ' + ' '.join(cmd))
    return subprocess.call(cmd)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image', nargs='?', help='output of pack_assets.py')
    ap.add_argument('--port', required=True)
    ap.add_argument('--baud', default='921600')
    ap.add_argument('--erase', action='store_true',
                    help='blank the directory sector so the device reports '
                         '"no assets" -- the factory state')
    args = ap.parse_args()

    part_off, part_size = find_partition('storage')

    if args.erase:
        if args.image:
            raise SystemExit('--erase takes no image argument')
        print(f'storage @ 0x{part_off:x}: erasing first {SECTOR} B (asset table)')
        return esptool(args.port, args.baud,
                       'erase-region', hex(part_off), hex(SECTOR))

    if not args.image:
        raise SystemExit('need an image file (or --erase)')

    with open(args.image, 'rb') as f:
        image = bytearray(f.read())

    if image[0:4] != MAGIC:
        raise SystemExit(f'{args.image}: not an EEAS image (magic {bytes(image[0:4])!r})')
    if len(image) < HDR_SIZE:
        raise SystemExit(f'{args.image}: {len(image)} B is shorter than the table')
    if len(image) > part_size:
        raise SystemExit(f'{args.image}: {len(image)} B > storage partition {part_size} B')

    print(f'storage @ 0x{part_off:x} size {part_size/1024/1024:.1f} MiB')
    print(f'  image {len(image)/1024:.1f} KiB '
          f'({100.0*len(image)/part_size:.1f}% of the partition)')

    tmp = os.path.join(os.path.dirname(os.path.abspath(args.image)),
                       '_assets_nomagic.bin')
    headless = bytearray(image)
    headless[0:4] = b'\x00\x00\x00\x00'
    with open(tmp, 'wb') as f:
        f.write(headless)

    print('pass 1/2: payload, magic withheld')
    rc = esptool(args.port, args.baud, 'write-flash', hex(part_off), tmp)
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
    rc = esptool(args.port, args.baud, 'write-flash', hex(part_off), sec)
    if rc != 0:
        print('!! magic not written: the device will report "no assets". '
              'Re-run to finish.')
    return rc


if __name__ == '__main__':
    sys.exit(main())

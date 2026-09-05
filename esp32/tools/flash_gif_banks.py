#!/usr/bin/env python3
"""Write pre-encoded animation frame banks into the "storage" partition.

The banks are deliberately NOT part of the app binary (they are megabytes, and
every code change would re-flash them), so they get their own one-off step.

Two placement modes, because two callers with different needs share this script:

  product (one positional arg)
      offset 0    the single bank components/ui/pages/ui_page_gif.c plays
                  (GIF_BANK_OFFSET there). This is also where the phone will
                  eventually write over Bluetooth.

  bench (two positional args)
      offset 0        slot 0
      offset 2 MiB    slot 1
                  The two slots components/ui/bench/ui_bench_gif*.c compares.
                  Change the 2 MiB here and you must change it there. The gap
                  is not a size limit on slot 0, just a round number.

Rather than two esptool invocations, the banks are concatenated into one padded
image and written in a single pass: erase granularity is a 4 KiB sector, and
two overlapping writes into the same partition are easy to get wrong.

The absolute flash address comes from parsing the partition CSV, not from a
constant here -- the CSV lets the offset column be blank ("place after the
previous entry"), so a hardcoded address would silently rot the first time an
earlier partition changes size.

Usage:
    # product: one bank at offset 0
    python tools/flash_gif_banks.py --port COM12 ../tmp/gifbank/cat1_320.bin

    # bench: two slots
    python tools/flash_gif_banks.py --port COM12 slot0.bin slot1.bin

    # wipe the header so the device sees "no animation stored"
    python tools/flash_gif_banks.py --port COM12 --erase
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CSV = os.path.join(HERE, os.pardir, 'partitions', 'partitions_16mb.csv')

BANK_SLOT0_OFF = 0
BANK_SLOT1_OFF = 2 * 1024 * 1024

# Partition table lives at 0x8000 by convention and is 0xC00 long; the first
# data partition can therefore never start below 0x9000. Entries with a blank
# offset are placed right after the previous one, aligned: app partitions to
# 64 KiB, data partitions to 4 KiB.
ALIGN_APP = 0x10000
ALIGN_DATA = 0x1000


def parse_size(s):
    s = s.strip()
    if s.endswith(('K', 'k')):
        return int(s[:-1], 0) * 1024
    if s.endswith(('M', 'm')):
        return int(s[:-1], 0) * 1024 * 1024
    return int(s, 0)


def find_partition(name):
    """Return (offset, size) of a named partition, resolving blank offsets."""
    cursor = 0x9000
    with open(CSV, encoding='utf-8') as f:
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
    raise SystemExit(f'partition "{name}" not found in {CSV}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('slot0', nargs='?', help='bank at offset 0 (what the product plays)')
    ap.add_argument('slot1', nargs='?', help='bench only: bank at offset 2 MiB')
    ap.add_argument('--port', required=True)
    ap.add_argument('--baud', default='921600')
    ap.add_argument('--erase', action='store_true',
                    help='blank the bank header instead of writing a bank, so '
                         'the device reports "no animation stored" -- the '
                         'factory state the placeholder path has to handle')
    ap.add_argument('--out', default=None,
                    help='write the combined image here instead of flashing')
    args = ap.parse_args()

    part_off, part_size = find_partition('storage')

    if args.erase:
        if args.slot0:
            raise SystemExit('--erase takes no bank arguments')
        # One 4 KiB sector is the erase granularity, and it is enough: killing
        # the magic in the first 4 bytes is what makes gif_bank_open() report
        # NOT_FOUND. Erasing the whole 11 MB partition would take ~45 s for no
        # added effect.
        print(f'storage @ 0x{part_off:x}: erasing first 4 KiB (bank header)')
        cmd = [sys.executable, '-m', 'esptool', '--chip', 'esp32s3',
               '--port', args.port, '--baud', args.baud,
               'erase-region', hex(part_off), hex(0x1000)]
        print('+ ' + ' '.join(cmd))
        return subprocess.call(cmd)

    if not args.slot0:
        raise SystemExit('need a bank file (or --erase)')

    slot0 = open(args.slot0, 'rb').read()
    image = bytearray(slot0)

    slot1 = None
    if args.slot1:
        if len(slot0) > BANK_SLOT1_OFF:
            raise SystemExit(f'slot0 bank {len(slot0)} B overruns slot1 at '
                             f'{BANK_SLOT1_OFF} B')
        slot1 = open(args.slot1, 'rb').read()
        image += b'\xff' * (BANK_SLOT1_OFF - len(image))   # 0xFF == erased flash
        image += slot1

    if len(image) > part_size:
        raise SystemExit(f'combined image {len(image)} B > storage partition '
                         f'{part_size} B')

    print(f'storage @ 0x{part_off:x} size {part_size/1024/1024:.1f} MiB')
    print(f'  slot0 @ +0x{BANK_SLOT0_OFF:x}  {len(slot0)/1024/1024:.2f} MiB')
    if slot1 is not None:
        print(f'  slot1 @ +0x{BANK_SLOT1_OFF:x}  {len(slot1)/1024/1024:.2f} MiB')
    print(f'  image total {len(image)/1024/1024:.2f} MiB')

    out = args.out or os.path.join(os.path.dirname(os.path.abspath(args.slot0)),
                                   '_gifbanks_combined.bin')
    with open(out, 'wb') as f:
        f.write(image)
    if args.out:
        return 0

    cmd = [sys.executable, '-m', 'esptool', '--chip', 'esp32s3',
           '--port', args.port, '--baud', args.baud,
           'write-flash', hex(part_off), out]
    print('+ ' + ' '.join(cmd))
    return subprocess.call(cmd)


if __name__ == '__main__':
    sys.exit(main())

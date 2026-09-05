#!/usr/bin/env python3
"""Pack wallpapers and animations into one storage-partition image.

Why this exists: the three demo wallpapers used to be RGB565 hex literals
compiled into the app (434312 bytes each, 1.27 MB of the 2.63 MB binary). They
never change with the code, so every OTA re-sent them -- and OTA is the slow
path here (~70 s over BLE). Compressed into the storage partition they are
247 KB total, the app drops to ~1.36 MB, and an OTA halves.

The image starts with a 1 KiB directory (asset_store.h, magic "EEAS") so the
firmware can find a variable number of variable-sized banks. Everything after
the table is ordinary EEGF banks -- byte for byte what gif_to_bank_compressed.py
emits, because both call eegf.py. A still image is a one-frame zlib(RGB565)
bank, not a second format: the device then has exactly one "decode a frame"
path, shared by the wallpaper page and the GIF page.

Write order matters: the magic has to reach flash LAST, so any interruption
leaves "no assets" rather than "assets whose contents are garbage" -- see the
atomicity note in asset_store.h. This script only builds the image (magic
included, at offset 0); getting the order right is flash_assets.py's job,
because esptool writes front to back and would otherwise lay the magic down
first.

Usage:
    # the product image: three wallpapers at 466, one animation at 336
    python tools/pack_assets.py --out build/assets.bin \\
        --image assets/demopic1.png --image assets/demopic2.png \\
        --image assets/demopic3.png \\
        --anim assets/dog1.gif

    # then flash it
    python tools/flash_assets.py --port COM12 build/assets.bin

Sizes are deliberately different for the two kinds:
  stills  466 (full panel) -- decoded once, so decode time does not matter
  anims   336              -- 466 does not play: measured 57.6 ms/frame, every
                             frame late; 336 is 28.6 ms and keeps up. See
                             components/gif_player/README.md.
"""
import argparse
import os
import struct
import sys

from eegf import FMT_MJPEG, FMT_ZLIB565, bank_from_gif, bank_from_image

MAGIC = b'EEAS'
VERSION = 1
HDR_SIZE = 1024
MAX_SLOTS = 16
SLOT_SIZE = 60
NAME_LEN = 48
ALIGN = 64

KIND_IMAGE = 1
KIND_ANIM = 2


def build_image(entries):
    """[(kind, name, bank_bytes)] -> the full partition image.

    Slot offsets are absolute within the partition (they include HDR_SIZE), so
    the firmware can hand one straight to gif_bank_open() without anyone having
    to remember to add the table size.
    """
    if len(entries) > MAX_SLOTS:
        raise SystemExit(f'{len(entries)} assets > {MAX_SLOTS} slots')

    payload = bytearray()
    slots = []
    for kind, name, bank in entries:
        payload += b'\x00' * ((-len(payload)) % ALIGN)
        slots.append((HDR_SIZE + len(payload), len(bank), kind, name))
        payload += bank

    table = bytearray(HDR_SIZE)
    # The magic goes into the image here; flash_assets.py is what holds it back
    # on the wire so it lands after everything it vouches for.
    table[0:4] = MAGIC
    struct.pack_into('<HHI', table, 4, VERSION, len(slots), 0)
    for i, (off, length, kind, name) in enumerate(slots):
        base = 12 + i * SLOT_SIZE
        nb = name.encode('utf-8')[:NAME_LEN - 1]
        struct.pack_into('<IIBB', table, base, off, length, kind, 0)
        table[base + 10:base + 10 + len(nb)] = nb

    return bytes(table) + bytes(payload), slots


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--image', action='append', default=[],
                    help='still image (PNG/JPG); repeatable, order = wallpaper order')
    ap.add_argument('--anim', action='append', default=[],
                    help='GIF; repeatable')
    ap.add_argument('--image-size', type=int, default=466,
                    help='stills are decoded once, so full panel size is free (default 466)')
    ap.add_argument('--anim-size', type=int, default=336,
                    help='466 does not play in real time; see gif_player/README.md (default 336)')
    ap.add_argument('--anim-format', choices=('mjpeg', 'zlib'), default='mjpeg')
    ap.add_argument('--quality', type=int, default=85)
    ap.add_argument('--mode', choices=('crop', 'pad'), default='crop')
    ap.add_argument('--bg', default='#ffffff')
    ap.add_argument('--max-frames', type=int, default=0)
    ap.add_argument('--stride-frames', type=int, default=1)
    args = ap.parse_args()

    if not args.image and not args.anim:
        raise SystemExit('nothing to pack: pass --image and/or --anim')

    entries = []
    for path in args.image:
        name = os.path.splitext(os.path.basename(path))[0]
        bank, _ = bank_from_image(path, args.image_size, mode=args.mode,
                                  bg=args.bg)
        entries.append((KIND_IMAGE, name, bank))
        print(f'  img  {name:<20} {args.image_size}^2  {len(bank)/1024:6.1f} KiB')

    fmt = FMT_MJPEG if args.anim_format == 'mjpeg' else FMT_ZLIB565
    for path in args.anim:
        name = os.path.splitext(os.path.basename(path))[0]
        bank, lengths = bank_from_gif(path, args.anim_size, fmt,
                                      quality=args.quality, mode=args.mode,
                                      bg=args.bg, max_frames=args.max_frames,
                                      stride_frames=args.stride_frames)
        entries.append((KIND_ANIM, name, bank))
        print(f'  anim {name:<20} {args.anim_size}^2  {len(bank)/1024:6.1f} KiB '
              f'({len(lengths)} frames, {args.anim_format})')

    image, slots = build_image(entries)

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, 'wb') as f:
        f.write(image)

    print(f'\n{args.out}: {len(image)/1024:.1f} KiB total '
          f'({len(slots)} slots, table {HDR_SIZE} B)')
    print(f'  BLE @ 40 KB/s: {len(image)/1024/40:.0f} s')
    return 0


if __name__ == '__main__':
    sys.exit(main())

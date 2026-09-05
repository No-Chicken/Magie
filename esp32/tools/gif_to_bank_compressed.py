#!/usr/bin/env python3
"""GIF -> compressed frame bank (MJPEG or zlib-RGB565).

Companion to gif_to_frames.py, which emits format 0 (raw RGB565). The raw
format answered the refresh question on hardware -- 466x466 direct from flash
runs at 37.5 fps -- and in doing so moved the bottleneck to capacity: 424 KiB
per frame means the storage partition holds about a second of animation (0.65 s
when it was 7 MB, ~1.0 s now that it is 11 MB) -- still nowhere near enough.

Both formats here are variable-size per frame, which the format-0 layout cannot
express (it finds a frame by multiplying). Hence bank version 2, which inserts
an offset/length table -- the layout lives in eegf.py and is documented in
components/gif_player/include/gif_bank.h.

This script writes ONE bank to a file, which is what the bench and any
throwaway measurement wants. To put several assets into the storage partition
together (wallpapers + animation, with a directory table), use pack_assets.py
-- it calls the same encoder in eegf.py, so the bank bytes are identical.

Usage:
    gif_to_bank_compressed.py out.bin src.gif --size 466 --format mjpeg --quality 85
"""
import argparse
import sys

from eegf import FMT_MJPEG, FMT_ZLIB565, bank_from_gif


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('src')
    ap.add_argument('--size', type=int, required=True)
    ap.add_argument('--mode', choices=('crop', 'pad'), default='crop')
    ap.add_argument('--format', choices=('mjpeg', 'zlib'), required=True)
    ap.add_argument('--quality', type=int, default=85)
    ap.add_argument('--max-frames', type=int, default=0)
    ap.add_argument('--stride-frames', type=int, default=1)
    ap.add_argument('--bg', default='#ffffff')
    args = ap.parse_args()

    fmt = FMT_MJPEG if args.format == 'mjpeg' else FMT_ZLIB565
    bank, lengths = bank_from_gif(args.src, args.size, fmt,
                                  quality=args.quality, mode=args.mode,
                                  bg=args.bg, max_frames=args.max_frames,
                                  stride_frames=args.stride_frames)

    with open(args.out, 'wb') as f:
        f.write(bank)

    n = len(lengths)
    size = args.size
    raw = size * size * 2
    avg = sum(lengths) / n
    print(f'{args.out}: {size}x{size} {n} frames {args.format}'
          f'{f" q{args.quality}" if args.format == "mjpeg" else ""}')
    print(f'  avg {avg/1024:.1f} KiB/frame  max {max(lengths)/1024:.1f} KiB  '
          f'ratio {raw/avg:.2f}x  total {len(bank)/1024/1024:.2f} MiB')
    return 0


if __name__ == '__main__':
    sys.exit(main())

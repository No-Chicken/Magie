#!/usr/bin/env python3
"""GIF -> flat pre-decoded frame bank for the EEBadge.

Why pre-decode at build time instead of on the device: a GIF frame is LZW-
compressed palette indices plus a disposal method, a transparency index and
(often) its own local colour table. Measured on this project's assets, cat1
uses disposal=2 ("restore to background") on all 80 frames and anim carries a
local colour table on all 38 -- so a device-side player would have to
implement palette switching and inter-frame composition just to show them.
Flattening here means the firmware receives independent, fixed-size,
randomly-addressable frames and the player contains no GIF logic at all.

Output layout (little-endian, matches the ESP32-S3):

    offset 0   magic   "EEGF"
           4   version u16 = 1
           6   format  u16   0 = RGB565 little-endian
           8   frames  u16
          10   width   u16
          12   height  u16
          14   stride  u16   bytes per row (= width * 2)
          16   reserved u32
          20   delays  u16 * frames   milliseconds per frame
              (padded to FRAME_ALIGN)
              frame 0, frame 1, ...   each height * stride bytes

Frame payloads start at a FRAME_ALIGN boundary and every frame is the same
size, so the player computes a frame address with a multiply -- no index table
and no per-frame parsing at runtime.

Usage:
    gif_to_frames.py out.bin src.gif --size 466 --mode crop --max-frames 10
"""
import argparse
import struct
import sys

import numpy as np
from PIL import Image, ImageSequence

MAGIC = b'EEGF'
VERSION = 1
FMT_RGB565 = 0
# 64 B is the cache line / DMA-friendly alignment on the S3. Frames also end up
# 4-byte aligned, which LVGL's draw buffer alignment (CONFIG_LV_DRAW_BUF_ALIGN=4)
# wants for the source pointer.
FRAME_ALIGN = 64


def to_rgb565(im):
    """RGB888 -> RGB565 little-endian bytes.

    numpy rather than a Python loop: a 466x466 frame is 217k pixels, and at
    ~1 us/pixel a 10-frame bank took minutes. This is the same arithmetic
    vectorised.
    """
    a = np.asarray(im, dtype=np.uint16)
    v = ((a[:, :, 0] & 0xF8) << 8) | ((a[:, :, 1] & 0xFC) << 3) | (a[:, :, 2] >> 3)
    return v.astype('<u2').tobytes()


def fit(im, size, mode, bg):
    """Bring a frame to size x size."""
    w, h = im.size
    if mode == 'crop':
        # Scale so the short side covers, then centre-crop. Fills the screen,
        # loses the edges of a non-square source.
        s = max(size / w, size / h)
        nw, nh = max(1, round(w * s)), max(1, round(h * s))
        im = im.resize((nw, nh), Image.LANCZOS)
        left, top = (nw - size) // 2, (nh - size) // 2
        return im.crop((left, top, left + size, top + size))
    if mode == 'pad':
        # Scale so the long side fits, then centre on a solid background.
        s = min(size / w, size / h)
        nw, nh = max(1, round(w * s)), max(1, round(h * s))
        im = im.resize((nw, nh), Image.LANCZOS)
        canvas = Image.new('RGB', (size, size), bg)
        canvas.paste(im, ((size - nw) // 2, (size - nh) // 2))
        return canvas
    raise SystemExit(f'unknown mode {mode}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('src')
    ap.add_argument('--size', type=int, required=True)
    ap.add_argument('--mode', choices=('crop', 'pad'), default='crop')
    ap.add_argument('--max-frames', type=int, default=0, help='0 = all')
    ap.add_argument('--stride-frames', type=int, default=1,
                    help='keep every Nth frame (thins a long GIF without '
                         'changing its look)')
    ap.add_argument('--bg', default='#ffffff', help='pad mode background')
    args = ap.parse_args()

    src = Image.open(args.src)
    frames, delays = [], []
    for idx, fr in enumerate(ImageSequence.Iterator(src)):
        if idx % args.stride_frames:
            continue
        # convert('RGB') resolves palette, transparency and disposal for us --
        # PIL composites onto the running canvas as it iterates, which is
        # exactly the flattening we want.
        rgb = fr.convert('RGB')
        frames.append(fit(rgb, args.size, args.mode, args.bg))
        # GIF stores delay in 1/100 s; PIL surfaces it in ms already.
        d = fr.info.get('duration', 0)
        delays.append(d * args.stride_frames if d else 0)
        if args.max_frames and len(frames) >= args.max_frames:
            break

    if not frames:
        raise SystemExit('no frames decoded')

    size = args.size
    stride = size * 2
    frame_bytes = size * stride
    hdr_len = 20 + 2 * len(frames)
    pad = (-hdr_len) % FRAME_ALIGN

    hdr = MAGIC + struct.pack('<HHHHHHI', VERSION, FMT_RGB565, len(frames),
                              size, size, stride, 0)
    hdr += b''.join(struct.pack('<H', min(d, 0xFFFF)) for d in delays)
    hdr += b'\x00' * pad

    with open(args.out, 'wb') as f:
        f.write(hdr)
        for im in frames:
            data = to_rgb565(im)
            assert len(data) == frame_bytes, (len(data), frame_bytes)
            f.write(data)

    total = len(hdr) + frame_bytes * len(frames)
    nz = [d for d in delays if d]
    print(f'{args.out}: {size}x{size} {len(frames)} frames  '
          f'{frame_bytes/1024:.0f} KiB/frame  total {total/1024/1024:.2f} MiB')
    if nz:
        print(f'  delays ms: min {min(nz)} max {max(nz)} '
              f'-> peak {1000/min(nz):.1f} fps')
    return 0


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""GIF -> compressed frame bank (MJPEG or zlib-RGB565).

Companion to gif_to_frames.py, which emits format 0 (raw RGB565). The raw
format answered the refresh question on hardware -- 466x466 direct from flash
runs at 37.5 fps -- and in doing so moved the bottleneck to capacity: 424 KiB
per frame means the 7 MB storage partition holds 0.65 s of animation.

Both formats here are variable-size per frame, which the format-0 layout cannot
express (it finds a frame by multiplying). Hence bank version 2, which inserts
an offset/length table:

    offset 0   magic   "EEGF"
           4   version u16 = 2
           6   format  u16   1 = MJPEG, 2 = zlib(RGB565LE)
           8   frames  u16
          10   width   u16
          12   height   u16
          14   stride  u16   bytes per row of the DECODED frame (= width * 2)
          16   max_enc u32   largest encoded frame, so the player can size one
                             scratch buffer up front instead of per frame
          20   delays  u16 * frames    milliseconds
              offsets u32 * frames    from the start of the payload area
              lengths u32 * frames    encoded bytes
              (padded to FRAME_ALIGN)
              encoded frame 0, 1, ... each padded to FRAME_ALIGN

max_enc exists so the firmware never has to malloc mid-playback. Frames are
individually aligned so a DMA-capable read of one does not straddle the
previous frame's tail.

Usage:
    gif_to_bank_compressed.py out.bin src.gif --size 466 --format mjpeg --quality 85
"""
import argparse
import io
import struct
import sys
import zlib

import numpy as np
from PIL import Image, ImageSequence

MAGIC = b'EEGF'
VERSION = 2
FMT_MJPEG = 1
FMT_ZLIB565 = 2
FRAME_ALIGN = 64


def to_rgb565(im):
    a = np.asarray(im, dtype=np.uint16)
    v = ((a[:, :, 0] & 0xF8) << 8) | ((a[:, :, 1] & 0xFC) << 3) | (a[:, :, 2] >> 3)
    return v.astype('<u2').tobytes()


def flatten(fr, bg):
    """One GIF frame -> RGB, transparency composited onto `bg`.

    NOT fr.convert('RGB'): that drops the alpha channel by compositing onto
    black, so a transparent-background GIF (all four of this project's assets
    are) renders as artwork on a black square. On an AMOLED that reads as
    "the panel is off there", which is a plausible look by accident but not a
    choice anyone made.

    convert('RGBA') resolves palette + transparency + disposal (PIL composites
    onto its running canvas as the iterator advances), then alpha_composite
    puts it on the intended background.
    """
    rgba = fr.convert('RGBA')
    canvas = Image.new('RGBA', rgba.size, bg)
    return Image.alpha_composite(canvas, rgba).convert('RGB')


def fit(im, size, mode, bg):
    w, h = im.size
    if mode == 'crop':
        s = max(size / w, size / h)
        nw, nh = max(1, round(w * s)), max(1, round(h * s))
        im = im.resize((nw, nh), Image.LANCZOS)
        left, top = (nw - size) // 2, (nh - size) // 2
        return im.crop((left, top, left + size, top + size))
    s = min(size / w, size / h)
    nw, nh = max(1, round(w * s)), max(1, round(h * s))
    im = im.resize((nw, nh), Image.LANCZOS)
    canvas = Image.new('RGB', (size, size), bg)
    canvas.paste(im, ((size - nw) // 2, (size - nh) // 2))
    return canvas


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

    src = Image.open(args.src)
    encoded, delays = [], []
    # A GIF's delay is per-frame, and --stride-frames drops frames, so the kept
    # frame must absorb the delay of the ones dropped after it -- otherwise
    # thinning a GIF silently speeds it up. Accumulate into a carry.
    carry = 0
    for idx, fr in enumerate(ImageSequence.Iterator(src)):
        d = fr.info.get('duration', 0) or 0
        if idx % args.stride_frames:
            carry += d
            continue
        im = fit(flatten(fr, args.bg), args.size, args.mode, args.bg)
        if args.format == 'mjpeg':
            buf = io.BytesIO()
            # optimize=False is REQUIRED, not a tuning choice: with optimize=True
            # PIL emits per-image optimised Huffman tables, and
            # espressif__esp_new_jpeg rejects those streams with
            # JPEG_ERR_INVALID_PARAM (measured -- every frame failed at
            # parse_header). Standard tables cost ~5% size and decode fine.
            #
            # subsampling=2 (4:2:0) rather than 0 (4:4:4): measured on device,
            # 4:2:0 decodes in 35.7 ms vs 51.1 ms for 4:4:4 at 466x466 -- 43%
            # slower for chroma detail that is nearly invisible on this art.
            im.save(buf, 'JPEG', quality=args.quality, optimize=False,
                    subsampling=2)
            encoded.append(buf.getvalue())
        else:
            encoded.append(zlib.compress(to_rgb565(im), 9))
        # GIF stores delay in 1/100 s; PIL surfaces it in ms already. A 0 delay
        # means "as fast as possible" in the spec, which every viewer clamps --
        # browsers use 100 ms. Clamp here so the device never sees 0 and has to
        # invent a policy.
        eff = d + carry
        carry = 0
        delays.append(eff if eff else 100)
        if args.max_frames and len(encoded) >= args.max_frames:
            break

    if not encoded:
        raise SystemExit('no frames decoded')

    n = len(encoded)
    size = args.size
    fmt = FMT_MJPEG if args.format == 'mjpeg' else FMT_ZLIB565
    hdr_len = 20 + 2 * n + 4 * n + 4 * n
    hdr_pad = (-hdr_len) % FRAME_ALIGN

    offsets, lengths, payload = [], [], bytearray()
    for e in encoded:
        offsets.append(len(payload))
        lengths.append(len(e))
        payload += e
        payload += b'\x00' * ((-len(payload)) % FRAME_ALIGN)

    hdr = MAGIC + struct.pack('<HHHHHHI', VERSION, fmt, n, size, size,
                              size * 2, max(lengths))
    hdr += struct.pack(f'<{n}H', *[min(d, 0xFFFF) for d in delays])
    hdr += struct.pack(f'<{n}I', *offsets)
    hdr += struct.pack(f'<{n}I', *lengths)
    hdr += b'\x00' * hdr_pad

    with open(args.out, 'wb') as f:
        f.write(hdr)
        f.write(payload)

    raw = size * size * 2
    avg = sum(lengths) / n
    total = len(hdr) + len(payload)
    print(f'{args.out}: {size}x{size} {n} frames {args.format}'
          f'{f" q{args.quality}" if args.format == "mjpeg" else ""}')
    print(f'  avg {avg/1024:.1f} KiB/frame  max {max(lengths)/1024:.1f} KiB  '
          f'ratio {raw/avg:.2f}x  total {total/1024/1024:.2f} MiB')
    nz = [d for d in delays if d]
    if nz:
        print(f'  delays ms: min {min(nz)} max {max(nz)} '
              f'-> peak {1000/min(nz):.1f} fps')
    return 0


if __name__ == '__main__':
    sys.exit(main())

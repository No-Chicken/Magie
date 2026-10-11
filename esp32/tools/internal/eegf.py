#!/usr/bin/env python3
"""EEGF bank encoding -- the shared half of gif_to_bank_compressed.py.

Extracted so pack_assets.py can build banks without shelling out to the CLI
tool or copy-pasting the encoder. The two callers need the same bytes: a bank
written by either must be readable by components/gif_player/gif_bank.c, and
the JPEG constraints below are the kind of thing that gets fixed in one copy
and not the other.

Format (version 2) is documented in components/gif_player/include/gif_bank.h;
this module is the only place that writes it.
"""
import io
import struct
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


def encode_frame(im, fmt, quality=85):
    """One fitted RGB image -> the bytes that go in the bank."""
    if fmt == FMT_MJPEG:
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
        im.save(buf, 'JPEG', quality=quality, optimize=False, subsampling=2)
        return buf.getvalue()
    return zlib.compress(to_rgb565(im), 9)


def build_bank(encoded, delays, size, fmt):
    """Frame bytes + per-frame delays -> one complete EEGF bank."""
    if not encoded:
        raise ValueError('no frames')
    n = len(encoded)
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
    return bytes(hdr) + bytes(payload), lengths


def bank_from_gif(path, size, fmt, quality=85, mode='crop', bg='#ffffff',
                  max_frames=0, stride_frames=1):
    """A GIF file -> one animation bank."""
    src = Image.open(path)
    encoded, delays = [], []
    # A GIF's delay is per-frame, and stride_frames drops frames, so the kept
    # frame must absorb the delay of the ones dropped after it -- otherwise
    # thinning a GIF silently speeds it up. Accumulate into a carry.
    carry = 0
    for idx, fr in enumerate(ImageSequence.Iterator(src)):
        d = fr.info.get('duration', 0) or 0
        if idx % stride_frames:
            carry += d
            continue
        im = fit(flatten(fr, bg), size, mode, bg)
        encoded.append(encode_frame(im, fmt, quality))
        # GIF stores delay in 1/100 s; PIL surfaces it in ms already. A 0 delay
        # means "as fast as possible" in the spec, which every viewer clamps --
        # browsers use 100 ms. Clamp here so the device never sees 0 and has to
        # invent a policy.
        eff = d + carry
        carry = 0
        delays.append(eff if eff else 100)
        if max_frames and len(encoded) >= max_frames:
            break
    return build_bank(encoded, delays, size, fmt)


def bank_from_image(path, size, mode='crop', bg='#ffffff'):
    """A still image -> a one-frame zlib(RGB565) bank.

    Deliberately the same container as an animation rather than a second
    format: the device then has one code path for "decode a frame from a
    bank", and the wallpaper page and the GIF page share it. A still is just
    frames=1, and its delay is meaningless (nothing advances) -- store 0 as
    the honest value... except gif_bank.c treats the delay table as playback
    timing, so use 100 to keep any generic player from busy-looping on it.
    """
    im = fit(Image.open(path).convert('RGB'), size, mode, bg)
    return build_bank([encode_frame(im, FMT_ZLIB565)], [100], size, FMT_ZLIB565)

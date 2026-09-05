#!/usr/bin/env python3
"""One image or GIF -> one EEGF bank file, ready to push over BLE.

Why this exists alongside pack_assets.py: that script builds a whole partition
image (directory table + every bank) for serial flashing, which is the factory
path. This one emits a single bank, which is what the BLE path needs -- the
device already has a directory and appends one slot to it.

It is also the encoder half of the eventual phone app. The badge never encodes:
a 466^2 zlib frame needs PIL-class tooling and 424 KiB of scratch. Keeping the
encode step separate here means tools/assets_push.py exercises exactly the
device-side path a phone will use -- receive an opaque bank, store it.

Practical reason for the split too: on this machine PIL lives in the Espressif
venv and bleak lives in C:/Python314, and neither has both. So encoding and
pushing are two commands by two interpreters whether or not the design wanted it.

Sizes default per kind, for the reason measured in gif_player/README.md:
  stills  466 (full panel) -- decoded once, so decode time does not matter
  anims   336              -- 466 does not play: 57.6 ms/frame against a 40 ms
                             budget; 336 is 28.6 ms and keeps up

Usage:
    # a wallpaper
    python tools/bank_from_file.py assets/demopic1.png build/one.bank

    # an animation (kind is inferred from the extension)
    python tools/bank_from_file.py assets/dog1.gif build/dog.bank

    # then push it (needs the bleak interpreter, see assets_push.py)
    python tools/assets_push.py build/one.bank --name sunset --kind image
"""
import argparse
import os
import sys

from eegf import FMT_MJPEG, FMT_ZLIB565, bank_from_gif, bank_from_image

# 静态图和动画的默认边长不同，理由见模块开头。
DEFAULT_IMAGE_SIZE = 466
DEFAULT_ANIM_SIZE = 336


def main():
    ap = argparse.ArgumentParser(
        description="把一张图或一个 GIF 编码成单个 EEGF bank",
        epilog="产物用 tools/assets_push.py 通过蓝牙推给设备。")
    ap.add_argument('src', help='源文件：PNG/JPG（静态图）或 GIF（动画）')
    ap.add_argument('out', help='输出的 bank 文件')
    ap.add_argument('--kind', choices=('image', 'anim'),
                    help='默认按扩展名推断：.gif -> anim，其它 -> image')
    ap.add_argument('--size', type=int,
                    help=f'边长（默认静态图 {DEFAULT_IMAGE_SIZE}、'
                         f'动画 {DEFAULT_ANIM_SIZE}）')
    ap.add_argument('--mode', choices=('crop', 'pad'), default='crop')
    ap.add_argument('--format', choices=('mjpeg', 'zlib'), default='mjpeg',
                    help='只对动画有效；静态图恒为 zlib(RGB565)')
    ap.add_argument('--quality', type=int, default=85)
    ap.add_argument('--max-frames', type=int, default=0)
    ap.add_argument('--stride-frames', type=int, default=1)
    ap.add_argument('--bg', default='#ffffff',
                    help='pad 模式的留白色，要和 ui_page_gif.c 的背景一致')
    args = ap.parse_args()

    kind = args.kind
    if kind is None:
        kind = 'anim' if args.src.lower().endswith('.gif') else 'image'

    if kind == 'image':
        size = args.size or DEFAULT_IMAGE_SIZE
        # 静态图恒用 zlib(RGB565)：它只解一次，所以解码时间无关紧要，而无损
        # 比 MJPEG 好看。理由和 pack_assets.py 一致（同一个 bank_from_image）。
        bank, lengths = bank_from_image(args.src, size, mode=args.mode,
                                        bg=args.bg)
        fmt_name = 'zlib'
    else:
        size = args.size or DEFAULT_ANIM_SIZE
        fmt = FMT_MJPEG if args.format == 'mjpeg' else FMT_ZLIB565
        bank, lengths = bank_from_gif(args.src, size, fmt,
                                      quality=args.quality, mode=args.mode,
                                      bg=args.bg, max_frames=args.max_frames,
                                      stride_frames=args.stride_frames)
        fmt_name = args.format

    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)
    with open(args.out, 'wb') as f:
        f.write(bank)

    print(f'{args.out}: {len(bank)/1024:.1f} KiB  {size}^2  {kind}/{fmt_name}  '
          f'{len(lengths)} 帧')
    # 蓝牙是这条路上唯一慢的一段，先说出来省得以为卡住了。40 KB/s 是实测值
    # （2.63 MB / 70.6 s），见根 README「OTA 实测」。
    print(f'  BLE @ 40 KB/s: 约 {len(bank)/1024/40:.0f} s')
    return 0


if __name__ == '__main__':
    sys.exit(main())

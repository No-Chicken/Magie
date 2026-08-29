#!/usr/bin/env python3
"""把 GIF 的结构信息读出来：画布尺寸、帧数、每帧延时、以及换算成 466x466 RGB565
   之后预解码要多少内存。

为什么自己解析而不用 PIL：这台机器的 IDF venv 里没有 Pillow，而要的信息全在
GIF89a 的头部和各个块的定长字段里，照着规范走一遍比装依赖省事。

GIF 的帧延时是**每帧各自**记在 Graphic Control Extension 里的（0x21 0xF9），
单位 1/100 秒，所以同一个文件里不同帧可以有不同延时 —— 没有「这个 GIF 的帧率」
这一个数，只有「这一帧显示多久」。本脚本把各延时的分布打出来，而不是只报平均。
"""
import struct
import sys
from pathlib import Path

PANEL_PX = 466
BYTES_PER_PX = 2  # RGB565


def skip_sub_blocks(data: bytes, i: int) -> int:
    """跳过一串 sub-block（每块 1 字节长度 + 内容，0 结束）。"""
    while i < len(data):
        n = data[i]
        i += 1
        if n == 0:
            return i
        i += n
    return i


def parse(path: Path) -> dict:
    data = path.read_bytes()
    if data[:6] not in (b"GIF89a", b"GIF87a"):
        raise ValueError(f"{path.name}: 不是 GIF（magic={data[:6]!r}）")

    width, height = struct.unpack_from("<HH", data, 6)
    flags = data[10]
    i = 13
    if flags & 0x80:  # 全局调色板
        i += 3 * (2 ** ((flags & 0x07) + 1))

    delays_cs = []      # 每帧延时，单位 1/100 s
    frames = 0
    pending_delay = None

    while i < len(data):
        block = data[i]
        if block == 0x3B:      # trailer
            break
        if block == 0x21:      # extension
            label = data[i + 1]
            i += 2
            if label == 0xF9:  # Graphic Control Extension
                # 定长 4 字节：packed, delay(2, 小端), transparent index
                size = data[i]
                pending_delay = struct.unpack_from("<H", data, i + 2)[0]
                i += 1 + size
                i = skip_sub_blocks(data, i)
            else:
                i = skip_sub_blocks(data, i)
        elif block == 0x2C:    # image descriptor = 一帧
            frames += 1
            delays_cs.append(pending_delay if pending_delay is not None else 0)
            pending_delay = None
            local_flags = data[i + 9]
            i += 10
            if local_flags & 0x80:  # 局部调色板
                i += 3 * (2 ** ((local_flags & 0x07) + 1))
            i += 1             # LZW min code size
            i = skip_sub_blocks(data, i)
        else:
            # 遇到不认识的字节说明前面的长度算错了，停下来而不是瞎猜。
            break

    return {
        "name": path.name,
        "bytes": len(data),
        "w": width,
        "h": height,
        "frames": frames,
        "delays_cs": delays_cs,
    }


def report(info: dict) -> None:
    delays = info["delays_cs"]
    # 0 延时按 GIF 惯例由播放器决定，浏览器普遍当 100ms；这里原样报出来不替换，
    # 免得把「文件没写」和「文件写了 0」混为一谈。
    uniq = sorted(set(delays))
    total_ms = sum(d * 10 for d in delays)

    print(f"\n=== {info['name']} ===")
    print(f"  画布      {info['w']}x{info['h']}   文件 {info['bytes']/1e6:.2f} MB")
    print(f"  帧数      {info['frames']}")
    if uniq:
        shown = ", ".join(f"{d*10}ms x{delays.count(d)}" for d in uniq[:6])
        print(f"  帧延时    {shown}{' ...' if len(uniq) > 6 else ''}")
    if total_ms:
        print(f"  总时长    {total_ms/1000:.2f} s"
              f"   平均 {info['frames']*1000/total_ms:.1f} fps")

    # 预解码内存：按等比缩放到能放进 466x466 之后算。
    scale = min(PANEL_PX / info["w"], PANEL_PX / info["h"])
    fit_w = int(info["w"] * scale)
    fit_h = int(info["h"] * scale)
    per_frame = fit_w * fit_h * BYTES_PER_PX
    total = per_frame * info["frames"]
    print(f"  等比缩放到 {fit_w}x{fit_h}（放得进 {PANEL_PX}x{PANEL_PX}）")
    print(f"    单帧 RGB565 {per_frame/1024:.0f} KB"
          f"   全部 {info['frames']} 帧 {total/1e6:.1f} MB")


def main() -> int:
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        print("用法: gif_info.py <file.gif> [more.gif ...]")
        return 2
    for a in args:
        try:
            report(parse(Path(a)))
        except Exception as exc:      # noqa: BLE001 — 报错继续看下一个文件
            print(f"\n=== {a} ===\n  解析失败: {exc}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

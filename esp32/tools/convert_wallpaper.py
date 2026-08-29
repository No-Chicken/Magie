#!/usr/bin/env python3
"""把 SquareLine 导出的壁纸转成无 alpha 的大端（SWAPPED）RGB565 C 数组。

demopic2/3 导出时已是 RGB565（434312 字节），原样搬运；
demopic1 是 RGB565A8（651468 = 434312 + 217156），剥掉 A8 平面。
剥离前校验 alpha 全为 0xFF，否则报错退出（不静默丢弃可见像素）。

最后再两两交换字节存成 LV_COLOR_FORMAT_RGB565_SWAPPED。原因见
bsp_display.c 里 lv_display_set_color_format() 那段注释：显示缓冲整个走大端，
省掉每帧一次 424 KB 的 PSRAM 字节交换。资源跟着换成 SWAPPED，blit 才能命中
lv_memcpy 快路径；留成小端的话会逐像素转，开销只是从 flush 挪到渲染。
"""
import re
import sys
from pathlib import Path

SRC_DIR = Path("C:/projects/SquareLine_Projects/Ebadge/export/images")
DST_DIR = Path(__file__).resolve().parent.parent / "components/ui/images"
W = H = 466
RGB565_SIZE = W * H * 2        # 434312
RGB565A8_SIZE = W * H * 3      # 651468


def parse_data(text):
    m = re.search(r"_data\[\]\s*=\s*\{(.*?)\};", text, re.S)
    if not m:
        raise ValueError("找不到 _data[] 数组")
    return [int(b, 16) for b in re.findall(r"0x[0-9A-Fa-f]{2}", m.group(1))]


def swap_bytes(data):
    """两两交换字节：小端 RGB565 -> 大端（SWAPPED）。"""
    out = bytearray(data)
    out[0::2], out[1::2] = data[1::2], data[0::2]
    return list(out)


def to_rgb565(name, data):
    if len(data) == RGB565_SIZE:
        print(f"{name}: 已是 RGB565，{len(data)} 字节")
        return data
    if len(data) != RGB565A8_SIZE:
        raise ValueError(f"{name}: 字节数 {len(data)} 既不是 {RGB565_SIZE} 也不是 {RGB565A8_SIZE}")
    rgb, alpha = data[:RGB565_SIZE], data[RGB565_SIZE:]
    bad = [(i, a) for i, a in enumerate(alpha) if a != 0xFF]
    if bad:
        raise ValueError(
            f"{name}: alpha 平面有 {len(bad)} 个非 0xFF 字节"
            f"（首个 alpha[{bad[0][0]}]={bad[0][1]:#04x}）。"
            "剥离会丢失可见的透明像素，请检查导出设置。"
        )
    print(f"{name}: 剥掉 {len(alpha)} 字节全不透明 alpha")
    return rgb


def emit(n, data):
    lines = [
        f"/* 壁纸 {n} —— 由 tools/convert_wallpaper.py 从 SquareLine 导出转换而来，请勿手改。",
        f"   466x466 大端 RGB565（SWAPPED，无 alpha），{len(data)} 字节。 */",
        '#include "lvgl.h"',
        "",
        "#ifndef LV_ATTRIBUTE_MEM_ALIGN",
        "#define LV_ATTRIBUTE_MEM_ALIGN",
        "#endif",
        "",
        f"static const LV_ATTRIBUTE_LARGE_CONST LV_ATTRIBUTE_MEM_ALIGN uint8_t img_wallpaper_{n}_data[] = {{",
    ]
    for i in range(0, len(data), 16):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",")
    lines += [
        "};",
        "",
        f"const lv_image_dsc_t img_wallpaper_{n} = {{",
        "    .header = {",
        "        .magic  = LV_IMAGE_HEADER_MAGIC,",
        "        .cf     = LV_COLOR_FORMAT_RGB565_SWAPPED,",
        f"        .w      = {W},",
        f"        .h      = {H},",
        f"        .stride = {W * 2},",
        "    },",
        f"    .data_size = {len(data)},",
        f"    .data      = img_wallpaper_{n}_data,",
        "};",
        "",
    ]
    out = DST_DIR / f"img_wallpaper_{n}.c"
    out.write_text("\n".join(lines), encoding="utf-8")
    print(f"  -> {out} ({len(data)} 字节)")


def main():
    DST_DIR.mkdir(parents=True, exist_ok=True)
    for n in (1, 2, 3):
        src = SRC_DIR / f"ui_img_demopic{n}_png.c"
        if not src.is_file():
            sys.exit(f"缺少输入文件：{src}")
        data = to_rgb565(src.name, parse_data(src.read_text(encoding="utf-8", errors="replace")))
        assert len(data) == RGB565_SIZE, f"输出应为 {RGB565_SIZE} 字节，实际 {len(data)}"
        emit(n, swap_bytes(data))
    print("三张壁纸全部转换完成（大端 SWAPPED）。")


if __name__ == "__main__":
    main()

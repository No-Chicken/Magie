"""从定稿 SVG 提取 LVGL A8 遮罩。仅更新美术资源时需要 PyMuPDF 和 Pillow。"""
from pathlib import Path
import xml.etree.ElementTree as ET

import pymupdf
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
SVG = "http://www.w3.org/2000/svg"
ET.register_namespace("", SVG)
source = ET.parse(ROOT / "docs/design/magie-logo-v2.svg").getroot()
groups = source.findall(f"{{{SVG}}}g")
definitions = {item.get("id"): item for item in source.find(f"{{{SVG}}}defs")}
output = ["/* 由 tools/codegen/generate_magie_boot.py 生成。 */"]

def sprite(name, elements, color, size):
    root = ET.Element(f"{{{SVG}}}svg", width=str(size), height=str(size))
    root.extend(elements)
    with pymupdf.open(stream=ET.tostring(root), filetype="svg") as doc:
        pix = doc[0].get_pixmap(alpha=True)
    # 渲染器给出预乘 RGBA，取最亮的色彩通道可同时保留抗锯齿和黑色镂空。
    channel = max(range(3), key=lambda i: color[i])
    mask = Image.frombytes("RGBA", (size, size), pix.samples).getchannel("RGB"[channel])
    mask = mask.point(lambda value: min(255, round(value * 255 / color[channel])))
    box = mask.getbbox()
    mask = mask.crop(box)
    data = mask.tobytes()
    rgb = int.from_bytes(bytes(color), "big")
    output.append(f"static const uint8_t {name}_data[] = {{")
    output.extend("    " + ",".join(str(v) for v in data[i:i+32]) + "," for i in range(0, len(data), 32))
    output.extend(["};", f"static const boot_sprite_t {name} = {{",
        f"    .image = {{.header = {{.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = {mask.width}, .h = {mask.height}, .stride = {mask.width}}},",
        f"              .data_size = sizeof({name}_data), .data = {name}_data}},",
        f"    .x = {box[0]}, .y = {box[1]}, .color = 0x{rgb:06x}", "};"])

for name, color in [("charm","FF5FA2"),("play","3FD8FF"),("diy","FFB938"),("bolt","FF8A3D"),("heart","FF4D5E")]:
    sprite(name, [definitions["g-"+name]], bytes.fromhex(color), 96)
for name, elements, color in [("word",groups[:1],"F2DAF4"),("spark",groups[1:2],"FFBE67"),
                              ("caption",groups[2:],"CABBDD")]:
    sprite(name, elements, bytes.fromhex(color), 466)
target = ROOT / "esp32/components/ui/pages/system/magie_boot_assets.inc"
target.write_text("\n".join(output)+"\n", encoding="utf-8")

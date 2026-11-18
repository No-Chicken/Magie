"""Generate desktop RGB565 fixtures: one app cover and one Home wallpaper."""
import argparse
from pathlib import Path

from PIL import Image


def rgb565(image: Image.Image) -> list[int]:
    return [((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3) for r, g, b in image.getdata()]


def flatten(source: Path) -> Image.Image:
    with Image.open(source) as image:
        image = image.convert("RGBA")
        background = Image.new("RGBA", image.size, (16, 20, 24, 255))
        background.alpha_composite(image)
        return background.convert("RGB")


def array(lines: list[str], name: str, values: list[int]) -> None:
    lines.append(f"static const uint16_t {name}[] = {{")
    for start in range(0, len(values), 16):
        lines.append("    " + ",".join(f"0x{value:04x}" for value in values[start:start + 16]) + ",")
    lines.append("};")


def generate(cover: Path, wallpaper: Path, output: Path) -> None:
    lines = [f"/* Generated from {cover.parent.name}/{cover.name} and {wallpaper.name}; do not edit. */",
             "#pragma once", "#include <stdint.h>"]
    image = flatten(cover)
    for edge in (150, 210):
        array(lines, f"simulator_app_cover_{edge}", rgb565(image.resize((edge, edge), Image.Resampling.LANCZOS)))
    still = flatten(wallpaper)
    if still.size != (466, 466):
        still = still.resize((466, 466), Image.Resampling.LANCZOS)
    lines.append("#define SIMULATOR_WALLPAPER_EDGE 466")
    array(lines, "simulator_wallpaper", rgb565(still))
    content = "\n".join(lines) + "\n"
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding="utf-8") != content:
        output.write_text(content, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cover", type=Path)
    parser.add_argument("wallpaper", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    generate(args.cover, args.wallpaper, args.output)

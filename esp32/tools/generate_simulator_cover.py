"""Generate desktop RGB565 fixtures from the current Flappy Bird cover."""
import argparse
from pathlib import Path

from PIL import Image


def generate(source: Path, output: Path) -> None:
    with Image.open(source) as image:
        image = image.convert("RGBA")
        background = Image.new("RGBA", image.size, (16, 20, 24, 255))
        background.alpha_composite(image)
        image = background.convert("RGB")
    lines = ["/* Generated from Flappy Bird cover.png; do not edit. */", "#pragma once", "#include <stdint.h>"]
    for edge in (150, 210):
        pixels = image.resize((edge, edge), Image.Resampling.LANCZOS)
        values = [((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
                  for r, g, b in pixels.getdata()]
        lines.append(f"static const uint16_t simulator_flappy_cover_{edge}[] = {{")
        for start in range(0, len(values), 16):
            lines.append("    " + ",".join(f"0x{value:04x}" for value in values[start:start + 16]) + ",")
        lines.append("};")
    content = "\n".join(lines) + "\n"
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding="utf-8") != content:
        output.write_text(content, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    generate(args.source, args.output)

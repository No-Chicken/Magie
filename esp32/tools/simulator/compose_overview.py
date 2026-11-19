"""Compose the Windows simulator's PNG screenshots into a grouped overview."""

import argparse
from pathlib import Path
import re
import sys

from PIL import Image, ImageDraw, ImageFont


GROUPS = (
    ("系统 System", ()),
    ("菜单与设置 Menu & Settings", ("hardware-test", "language", "menu", "settings", "version-info")),
    ("配对 Pairing", ("pair-",)),
    ("应用 Apps", ("app-", "games", "mobile-")),
    ("蓝牙传输 BLE transfer", ("ble-", "bluetooth-", "connected-", "receive-")),
    ("USB 传输 USB transfer", ("usb-",)),
)

COLUMNS = 8
TILE_EDGE = 233
GAP = 8
CAPTION_HEIGHT = 22
TILE_HEIGHT = CAPTION_HEIGHT + TILE_EDGE + GAP
SECTION_HEADER = 32
TITLE_HEIGHT = 68


def collect_screenshots(directory: Path, output: Path) -> list[list[Path]]:
    groups: list[list[Path]] = [[] for _ in GROUPS]
    output = output.resolve()
    for screenshot in sorted(directory.glob("*.png")):
        name = screenshot.stem
        if screenshot.resolve() == output or "-waiting-motion-" in name:
            continue
        if re.fullmatch(r"(ble|usb)-connected-[1-9]\d*", name):
            continue
        group = next(
            (index for index, (_, prefixes) in enumerate(GROUPS) if name.startswith(prefixes)),
            0,
        )
        groups[group].append(screenshot)
    return groups


def find_font() -> ImageFont.FreeTypeFont:
    for name in ("msyh.ttc", "NotoSansCJK-Regular.ttc"):
        try:
            return ImageFont.truetype(name, 32)
        except OSError:
            continue
    raise OSError("Install Microsoft YaHei or Noto Sans CJK to render the overview headings.")


def compose_overview(directory: Path, output: Path, title: str) -> int:
    groups = collect_screenshots(directory, output)
    sections = [(heading, paths) for (heading, _), paths in zip(GROUPS, groups) if paths]
    if not sections:
        raise ValueError(f"No overview screenshots found in {directory}")

    row_count = sum((len(paths) + COLUMNS - 1) // COLUMNS for _, paths in sections)
    width = COLUMNS * (TILE_EDGE + GAP) + GAP
    height = TITLE_HEIGHT + row_count * TILE_HEIGHT + len(sections) * SECTION_HEADER
    height += (len(sections) - 1) * GAP
    canvas = Image.new("RGB", (width, height), "#202123")
    draw = ImageDraw.Draw(canvas)
    title_font = find_font()
    section_font = title_font.font_variant(size=23)
    caption_font = title_font.font_variant(size=15)
    draw.text((GAP, 14), title, font=title_font, fill="#ffffff")

    y = TITLE_HEIGHT
    for heading, paths in sections:
        draw.text((GAP, y), heading, font=section_font, fill="#70b7ff")
        y += SECTION_HEADER
        for index, path in enumerate(paths):
            row, column = divmod(index, COLUMNS)
            x = GAP + column * (TILE_EDGE + GAP)
            top = y + row * TILE_HEIGHT
            draw.text((x, top), path.stem, font=caption_font, fill="#c9c9c9")
            with Image.open(path) as screenshot:
                tile = screenshot.convert("RGB").resize(
                    (TILE_EDGE, TILE_EDGE), Image.Resampling.LANCZOS
                )
            canvas.paste(tile, (x, top + CAPTION_HEIGHT))
        y += ((len(paths) + COLUMNS - 1) // COLUMNS) * TILE_HEIGHT + GAP

    output.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(output)
    return sum(len(paths) for _, paths in sections)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("screenshots", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--title", default="Magie · 仿真全景 (zh)")
    args = parser.parse_args()
    try:
        count = compose_overview(args.screenshots, args.output, args.title)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"{count} screens → {args.output}")

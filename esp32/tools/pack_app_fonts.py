"""Pack private App font bitmaps for load-time expansion, never draw-time RLE."""
from pathlib import Path
import hashlib
import json
import re
import sys
import zlib

root = Path(sys.argv[1])
records = []
for size in (16, 18, 20, 28, 38, 58):
    path = root / f"ui_app_font_{size}.c"
    code = path.read_text(encoding="utf-8")
    pattern = r"static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap\[\] = \{(.*?)\n\};"
    match = re.search(pattern, code, re.S)
    if not match:
        raise ValueError(f"Missing plain bitmap in {path}")
    body = re.sub(r"/\*.*?\*/", "", match[1], flags=re.S)
    pixels = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]+)", body))
    packed = zlib.compress(pixels, 9)
    lines = ["    " + ", ".join(f"0x{x:02x}" for x in packed[i:i+16]) + ","
             for i in range(0, len(packed), 16)]
    replacement = "static const uint8_t glyph_packed[] = {\n" + "\n".join(lines) + "\n};"
    code = code[:match.start()] + replacement + code[match.end():]
    code = code.replace('#include "lvgl.h"', '#include "lvgl.h"\n#include "ui_app_font_storage.h"')
    # lv_font_conv places the LVGL include inside a conditional; include our
    # resource contract unconditionally so both supported include styles work.
    if '#include "ui_app_font_storage.h"' not in code:
        code = '#include "ui_app_font_storage.h"\n' + code
    code = code.replace('static const lv_font_fmt_txt_dsc_t font_dsc', 'static lv_font_fmt_txt_dsc_t font_dsc')
    code = code.replace('.glyph_bitmap = glyph_bitmap,', '.glyph_bitmap = NULL,')
    marker = '/*-----------------\n *  PUBLIC FONT'
    resource = (f'const ui_app_font_resource_t ui_app_font_{size}_resource = {{\n'
                f'    &font_dsc, glyph_packed, sizeof(glyph_packed), {len(pixels)}\n}};\n\n')
    if marker not in code:
        raise ValueError(f"Missing font marker in {path}")
    code = code.replace(marker, resource + marker)
    path.write_text(code, encoding="utf-8", newline="\n")
    records.append(dict(size=size, pixel_bytes=len(pixels), packed_bytes=len(packed),
                        pixel_sha256=hashlib.sha256(pixels).hexdigest()))
(root/'manifest.json').write_text(json.dumps(records, indent=2)+'\n', encoding='utf-8')
print('APP_FONT_RESOURCES bytes=' + str(sum(r['pixel_bytes'] for r in records)) +
      ' packed=' + str(sum(r['packed_bytes'] for r in records)))

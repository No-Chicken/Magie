# EEBadge font pipeline

Current firmware uses `font_cjk_18/24/36/48.c`, `ui_font_iconfont*.c`, and the
language-aware roles in `ui_fonts.c/.h`. Generate CJK subsets from the single
`components/ui/i18n/strings.csv` inventory with `tools/generate_ui_fonts.ps1`.

The old EEPaki font outputs, font lock, three legacy UI corpora and
`verify-fonts.ps1` retired with the independent Launcher on 2026-09-06.
Use `tests/integration/main-ui.test.ps1` for the current LVGL UI/font regression.

Restored App views use `ui_app_font_16/18/20/28/38/58.c` through
`ui_app_visual.h`. Reproduce them with `tools/generate_app_visual_fonts.ps1 -Font
<NotoSansCJKsc-Regular.otf>`; the generator checks the original font SHA256,
uses lv_font_conv 1.5.3, and preserves the original App line height and baseline.
Unicode punctuation is specified by code point for Windows PowerShell compatibility.

Both font families store lossless compressed glyphs and require
`CONFIG_LV_USE_FONT_COMPRESSED=y`. When reusing an existing sdkconfig, enable
this option there too; defaults only initialize previously unset configuration.
Main still uses its original Deng font and role selection. For reproducible pixel
verification, generate a reference with `tools/generate_ui_fonts.ps1 -Uncompressed
-OutputDirectory .cache/font-plain`, configure `tools/font_storage_tests` with
`-DFONT_REFERENCE_DIR=<absolute reference path>`, build and run CTest. It compares
coverage, glyph metrics and every decoded A8 pixel against the compressed main fonts.

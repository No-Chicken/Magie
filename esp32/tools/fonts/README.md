# EEBadge font pipeline

Current firmware uses `font_cjk_18/24/36/48.c`, `ui_font_iconfont*.c`, and the
language-aware roles in `ui_fonts.c/.h`. Generate CJK subsets from the single
`components/ui/i18n/strings.csv` inventory with `tools/generate_ui_fonts.ps1`.

The old EEPaki font outputs, font lock, three legacy UI corpora and
`verify-fonts.ps1` retired with the independent Launcher on 2026-09-06.
Use `tests/integration/main-ui.test.ps1` for the current LVGL UI/font regression.

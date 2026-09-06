# Main typography

All pages and subapps use the existing `ui_font_get` / `ui_apply_font` roles:
CAPTION 18, BODY 24, TITLE 36, MENU_TITLE 48. Main selects built-in Montserrat
for English and Deng CJK for Chinese/Japanese. Static text is tagged with
`ui_i18n_tag` and refreshed with `ui_retranslate`; dynamic labels reapply their
role then render the current business value.

Generate the four ordinary 4bpp CJK fonts with `tools/generate_ui_fonts.ps1`.
The source remains Deng.ttf and the pinned lv_font_conv 1.5.3 converter.
Framework translations are present at every size. `font_roles.json` lists the
additional App translations rendered at each existing role; this avoids storing
unused large glyphs four times in the 2 MiB slot. Add new App keys to the role
that renders them. UI snapshots check actual visible text, font and line spacing.
`-IncludeSubappText -OutputDirectory <path>` generates a full CSV reference.

There is no private App font API, Noto font, packed glyph loader or private font
initialization allocation. Keep LV_USE_FONT_COMPRESSED disabled: main has two draw units and
LVGL 9.5's compressed fmt_txt decoder shares mutable RLE state.

`tools/font_storage_tests` compares every current glyph against the full ordinary
reference and every original main glyph against f2dce41. Pass absolute paths via
FONT_REFERENCE_DIR and MAIN_FONT_REFERENCE_DIR. Tests verify metrics/pixels and
two concurrent threads using the actual LVGL decoder. Original main references
can be exported with `git show f2dce41:esp32/components/ui/fonts/font_cjk_N.c`.
The old allocation-failure tests were removed together with their font loader;
no private font-loader allocation path remains to exercise.

# Font ownership and generation

Main uses its original Deng CJK font roles and icon fonts. Generate the four
ordinary, uncompressed CJK fonts with `tools/generate_ui_fonts.ps1`; the source
is `i18n/strings.csv`, excluding `APPS_*` because those labels belong to subapps.
`-IncludeSubappText` generates a superset reference; `-OutputDirectory` redirects
output. Main's two draw units and font role mappings stay unchanged.

Keep `CONFIG_LV_USE_FONT_COMPRESSED` disabled, including existing sdkconfig files.
LVGL 9.5's compressed fmt_txt decoder shares RLE state; two draw units can corrupt
each other's glyphs. Single-threaded pixel equivalence does not test this race.

Subapps own `components/ui/subapps/fonts`. Generate them with
`tools/generate_app_visual_fonts.ps1 -Font <original NotoSansCJKsc-Regular.otf>`.
The pinned source SHA256, original line heights/baselines and lv_font_conv 1.5.3
are retained. `-ReferenceDirectory` saves the ordinary generated fonts before
`pack_app_fonts.py` packs each bitmap array into a private zlib resource.

Every subapp build calls `ui_app_fonts_init()` before creating labels. This
expands all private bitmaps once, publishes them only after complete success and
keeps them immutable for the UI lifetime (including outgoing screens). Draw
threads only execute LVGL's ordinary bitmap decoder. Initialization allocates
93775 bytes of pixel data; the packed Flash bitmaps occupy 45000 bytes. Main
does not load these resources for Launcher icons, which are independent shapes.
Each size includes the translations rendered in that role; dynamic provider
fields retain ASCII coverage. UI snapshots check every visible label's glyphs.

`tools/font_storage_tests` compares the current main fonts against an ordinary
superset reference and all six subapp fonts against ordinary pre-pack references.
Configure with absolute `FONT_REFERENCE_DIR` and `APP_FONT_REFERENCE_DIR`, build
and run CTest. It checks glyph coverage, metrics, pixels, stable initialization
and two synchronized threads decoding different fonts. The main UI regression
also exercises first-boot Launcher before any subapp fonts load.

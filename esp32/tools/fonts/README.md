# EEBadge font pipeline

The device firmware consumes the reviewed LVGL 9 font outputs recorded in
`components/ui/fonts/font-lock.json`. They were generated with
`lv_font_conv@1.5.3` and imported from the locked EEPaki firmware commit through
`tools/import-source.ps1`; the source working tree is never copied directly.

Run `verify-fonts.ps1` after changing UI copy, corpora, font sources, or generated
outputs. Updating a font requires an intentional source-lock/source-map review,
regeneration with the pinned converter, updated SHA-256 values, a clean ESP-IDF
build, framebuffer glyph checks, and device review.

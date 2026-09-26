#!/usr/bin/env python3
"""Generate lv_i18n.h/lv_i18n.c from strings.csv.

Single source of truth for UI strings: strings.csv has one row per phrase key
and one column per language. This script turns it into the same enum-keyed
[lang][key] table the UI code has always called through _(KEY) — adding a
phrase is a CSV row, adding a language is a CSV column, and a missing
translation is a hard build failure instead of a silent empty string.

Run by components/ui/CMakeLists.txt as a build step; not meant to be run by
hand except for local debugging (`python gen_i18n.py strings.csv out_dir`).
"""
import csv
import re
import sys
from pathlib import Path

IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def fail(msg):
    print(f"gen_i18n.py: error: {msg}", file=sys.stderr)
    sys.exit(1)


def c_escape(s):
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r")


def main():
    if len(sys.argv) != 3:
        fail("usage: gen_i18n.py <strings.csv> <output_dir>")
    csv_path = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    out_dir.mkdir(parents=True, exist_ok=True)

    if not csv_path.is_file():
        fail(f"{csv_path} not found")

    with csv_path.open(newline="", encoding="utf-8-sig") as f:
        rows = [r for r in csv.reader(f) if r]

    if not rows:
        fail(f"{csv_path} is empty")

    header = rows[0]
    if header[0].strip() != "key":
        fail(f"{csv_path}: first header column must be 'key', got {header[0]!r}")
    langs = [c.strip() for c in header[1:]]
    if not langs:
        fail(f"{csv_path}: no language columns declared in header")
    for lang in langs:
        if not IDENT_RE.match(lang):
            fail(f"{csv_path}: language column {lang!r} is not a valid identifier")

    seen_keys = set()
    entries = []  # [(key, [text_per_lang]), ...]
    used_chars = {lang: set() for lang in langs}

    for lineno, row in enumerate(rows[1:], start=2):
        if all(cell.strip() == "" for cell in row):
            continue
        if len(row) != len(header):
            fail(f"{csv_path}:{lineno}: expected {len(header)} columns, got {len(row)}")
        key = row[0].strip()
        if not IDENT_RE.match(key):
            fail(f"{csv_path}:{lineno}: key {key!r} is not a valid identifier")
        if key in seen_keys:
            fail(f"{csv_path}:{lineno}: duplicate key {key!r}")
        seen_keys.add(key)

        texts = [c.strip() for c in row[1:]]
        for lang, text in zip(langs, texts):
            if text == "":
                fail(f"{csv_path}:{lineno}: key {key!r} is missing a translation for language {lang!r}")
            used_chars[lang].update(ch for ch in text if ord(ch) > 127)
        entries.append((key, texts))

    if not entries:
        fail(f"{csv_path} has no string entries")

    lang_enum = [f"LV_I18N_LANG_{lang.upper()}" for lang in langs]
    key_enum = [f"LV_I18N_{key}" for key, _ in entries]

    h_lines = [
        "/* 本文件由 components/ui/i18n/gen_i18n.py 从 strings.csv 自动生成。 */",
        "/* 不要手改 —— 改 strings.csv 然后重新生成。 */",
        "#pragma once",
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        "typedef enum {",
    ]
    h_lines += [f"    {name}," for name in lang_enum]
    h_lines += [
        "    LV_I18N_LANG_COUNT,",
        "} lv_i18n_lang_t;",
        "",
        "/* 词条 key，和 strings.csv 的行一一对应生成。 */",
        "typedef enum {",
    ]
    h_lines += [f"    {name}," for name in key_enum]
    h_lines += [
        "    LV_I18N_KEY_COUNT,",
        "} lv_i18n_key_t;",
        "",
        "/** 设置初始语言，不广播（初始化时调用一次）。 */",
        "void lv_i18n_init(lv_i18n_lang_t lang);",
        "",
        "/** 切换语言并广播 APP_EVT_LANG_CHANGED。 */",
        "void lv_i18n_set_lang(lv_i18n_lang_t lang);",
        "",
        "/** 当前语言。 */",
        "lv_i18n_lang_t lv_i18n_get_lang(void);",
        "",
        "/** 按当前语言查一个词条。 */",
        "const char *lv_i18n_get(lv_i18n_key_t key);",
        "",
        "/** 调用点上的简写。 */",
        "#define _(key) lv_i18n_get(key)",
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
    ]

    c_lines = [
        "/* 本文件由 components/ui/i18n/gen_i18n.py 从 strings.csv 自动生成。 */",
        "/* 不要手改 —— 改 strings.csv 然后重新生成。 */",
        '#include "lv_i18n.h"',
        '#include "app_bridge.h"',
        "",
        "static const char *s_table[LV_I18N_LANG_COUNT][LV_I18N_KEY_COUNT] = {",
    ]
    for li, lang_name in enumerate(lang_enum):
        c_lines.append(f"    [{lang_name}] = {{")
        for ki, (_, texts) in enumerate(entries):
            c_lines.append(f'        [{key_enum[ki]}] = "{c_escape(texts[li])}",')
        c_lines.append("    },")
    c_lines += [
        "};",
        "",
        f"static lv_i18n_lang_t s_lang = {lang_enum[0]};",
        "",
        "void lv_i18n_init(lv_i18n_lang_t lang)",
        "{",
        f"    s_lang = (lang < LV_I18N_LANG_COUNT) ? lang : {lang_enum[0]};",
        "}",
        "",
        "void lv_i18n_set_lang(lv_i18n_lang_t lang)",
        "{",
        "    if (lang >= LV_I18N_LANG_COUNT || lang == s_lang) {",
        "        return;",
        "    }",
        "    s_lang = lang;",
        "    app_event_post(APP_EVT_LANG_CHANGED, &s_lang, sizeof(s_lang));",
        "}",
        "",
        "lv_i18n_lang_t lv_i18n_get_lang(void)",
        "{",
        "    return s_lang;",
        "}",
        "",
        "const char *lv_i18n_get(lv_i18n_key_t key)",
        "{",
        "    if (key >= LV_I18N_KEY_COUNT) {",
        '        return "";',
        "    }",
        "    const char *s = s_table[s_lang][key];",
        '    return s ? s : "";',
        "}",
        "",
    ]

    (out_dir / "lv_i18n.h").write_text("\n".join(h_lines), encoding="utf-8", newline="\n")
    (out_dir / "lv_i18n.c").write_text("\n".join(c_lines), encoding="utf-8", newline="\n")

    for lang in langs:
        chars = "".join(sorted(used_chars[lang]))
        if chars:
            print(f"gen_i18n.py: language '{lang}' needs these non-ASCII glyphs: {chars}")
            print("  -> make sure this language's font subset(s) in components/ui/fonts/ "
                  "include them (see root README \"字体子集与 Flash 占用\"), and that "
                  "components/ui/fonts/ui_fonts.c has a row for every UI_FONT_ROLE_* "
                  "in this language.")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Read version single sources; generate private firmware build constants."""
import argparse
from pathlib import Path
import re

SEMVER = re.compile(r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(?:-(?P<pre>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?')

def read_version(path):
    value = Path(path).read_text(encoding='utf-8').strip()
    match = SEMVER.fullmatch(value)
    if len(value) > 31 or not match or any(
        item.isdigit() and len(item) > 1 and item.startswith('0')
        for item in (match.group('pre') or '').split('.') if match):
        raise ValueError(f'{path}: expected one semantic version of at most 31 ASCII bytes')
    return value

def render(firmware, tinyrt, sdk, lvgl):
    values = {'FIRMWARE': read_version(firmware), 'TINYRT': read_version(tinyrt), 'SDK': read_version(sdk)}
    header = Path(lvgl).read_text(encoding='utf-8')
    parts = []
    for name in ('MAJOR', 'MINOR', 'PATCH'):
        match = re.search(r'^\s*#define\s+LVGL_VERSION_' + name + r'\s+(\d+)\b', header, re.M)
        if not match: raise ValueError(f'{lvgl}: missing LVGL_VERSION_{name}')
        parts.append(match.group(1))
    values['LVGL'] = '.'.join(parts)
    return '/* Generated from VERSION files and linked LVGL header. */\n#pragma once\n' + ''.join(
        f'#define SVC_BUILT_{name}_VERSION "{value}"\n' for name, value in values.items())

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('firmware', 'tinyrt', 'sdk', 'lvgl', 'output'): parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    content = render(args.firmware, args.tinyrt, args.sdk, args.lvgl)
    if not args.output.exists() or args.output.read_text(encoding='utf-8') != content:
        args.output.write_text(content, encoding='utf-8', newline='\n')

if __name__ == '__main__': main()

"""Compile the production OTA entry/status functions with host radio doubles."""
from pathlib import Path
import sys

source = Path(sys.argv[1]).read_text(encoding='utf-8')
functions = []
for name in ('svc_ota_enable', 'svc_ota_status_get'):
    start = source.index('esp_err_t ' + name + '(')
    opening = source.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    functions.append(source[start:end])
Path(sys.argv[2]).write_text('\n\n'.join(functions), encoding='utf-8')

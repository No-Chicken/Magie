"""Execute production lifecycle/store and callback wrappers with deterministic radio doubles."""
import pathlib
import re
import sys

source, out = map(pathlib.Path, sys.argv[1:])
code = (source / 'ble_ota.c').read_text(encoding='utf-8')
names = ['callback_enter', 'callback_leave', 'management_access', 'ctrl_access',
         'data_access', 'gap_event', 'on_sync', 'on_reset', 'stop_host',
         'ble_ota_stop', 'ble_ota_pairing_recover']
functions = []
for name in names:
    match = re.search(r'^(?:static )?(?:bool|void|int|esp_err_t) ' + name + r'\([^;]*?\)\s*\{', code, re.M)
    if not match:
        continue  # Missing functions are a compiler/linker failure in the red phase.
    start, pos, depth = match.start(), match.end(), 1
    while depth:
        depth += (code[pos] == '{') - (code[pos] == '}')
        pos += 1
    functions.append(code[start:pos])
(out / 'lifecycle_under_test.h').write_text('\n'.join(functions), encoding='utf-8')
store = source / 'ble_pairing_store.c'
text = store.read_text(encoding='utf-8') if store.exists() else ''
text = re.sub(r'^#include[^\n]*\n', '', text, flags=re.M)
(out / 'store_under_test.h').write_text(text, encoding='utf-8')

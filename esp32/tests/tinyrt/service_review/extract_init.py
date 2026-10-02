"""Extract the actual initialization function for deterministic failure injection."""
from pathlib import Path
import re,sys
source=Path(sys.argv[1]).read_text(encoding='utf-8')
match=re.search(r'^esp_err_t svc_apps_init\([^\n]*\)\s*\{',source,re.M)
if not match:raise RuntimeError('production svc_apps_init missing')
start=match.start();cursor=source.index('{',start)+1;depth=1
while depth:
    if source[cursor]=='{':depth+=1
    elif source[cursor]=='}':depth-=1
    cursor+=1
Path(sys.argv[2]).write_text(source[start:cursor]+'\n',encoding='utf-8')
worker=re.search(r'^static void \*worker\(void \*unused\)\s*\{',source,re.M)
if not worker:raise RuntimeError('production worker missing')
loop=source.index('    uint32_t epoch = atomic_load(&disconnect_epoch);',worker.start())
# Execute the exact bootstrap and failure-return paths; the perpetual service
# loop is outside the initialization ownership contract under test.
Path(sys.argv[2]).with_name('service_worker_init_under_test.h').write_text(
    source[worker.start():loop]+'    return NULL;\n}\n',encoding='utf-8')

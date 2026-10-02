"""Exercise exact production management functions with independent boundaries."""
from pathlib import Path
import re
import sys
source=Path(sys.argv[1]).read_text(encoding='utf-8')
out=[]
for name in ('get32','put32','decode_id','encode_info','metadata_owner','runtime_owner','management_owner'):
    match=re.search(r'^static [^\n]+\b'+name+r'\([^\n]*\)\s*\{',source,re.M)
    if not match:
        if name=='runtime_owner':continue
        raise RuntimeError('Production function missing: '+name)
    start=match.start();cursor=source.index('{',start)+1;depth=1
    while depth:
        if source[cursor]=='{':depth+=1
        elif source[cursor]=='}':depth-=1
        cursor+=1
    out.append(source[start:cursor])
Path(sys.argv[2]).write_text('\n'.join(out)+'\n',encoding='utf-8')

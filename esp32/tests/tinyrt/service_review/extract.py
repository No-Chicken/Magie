from pathlib import Path
import re
import sys
source=Path(sys.argv[1]).read_text(encoding='utf-8')
functions=('desired','stop_owner','session_state','publish_current','start_owner','launch_current','event_owner','svc_apps_launch','svc_apps_stop','svc_apps_input','svc_apps_status_get')
out=[]
for name in functions:
 match=re.search(r'^(?:static )?[^\n]+\b'+name+r'\([^\n]*\)\s*\{',source,re.M)
 if not match: raise RuntimeError('Production function missing: '+name)
 start=match.start(); cursor=source.index('{',start)+1; depth=1
 while depth:
  if source[cursor]=='{': depth+=1
  elif source[cursor]=='}': depth-=1
  cursor+=1
 out.append(source[start:cursor])
Path(sys.argv[2]).write_text('\n'.join(out),encoding='utf-8')

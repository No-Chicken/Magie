from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text(encoding="utf-8")
out=[]
for name in ("state","refresh","finish_owner","session_state","publish_current","event_owner","get16","get32","put32","get64","put64","put16","decode_id","encode_info","uninstall_owner","uninstall_request_owner","list_owner","storage_owner","metadata_owner","runtime_owner","cover_owner","mobile_begin_owner","mobile_status_owner","mobile_respond_owner","management_owner","sync_epoch","request_current","svc_apps_status_get","svc_apps_uninstall_status_get","svc_apps_uninstall"):
 import re
 match=re.search(r"^(?:static )?[^\n]+\b"+name+r"\([^;{]*\)\s*\{",source,re.M)
 if not match:raise RuntimeError(name)
 start=match.start();i=source.index("{",start);depth=1;i+=1
 while depth:
  if source[i]=="{":depth+=1
  if source[i]=="}":depth-=1
  i+=1
 out.append(source[start:i])
Path(sys.argv[2]).write_text("\n".join(out),encoding="utf-8")

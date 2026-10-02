"""Bundle a pre-signed TinyRT package; never signs or embeds signing keys."""
import argparse,base64,json,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT.parent/'esp32'/'tinyrt-sdk'/'protocol'))
from client import package_info
p=argparse.ArgumentParser();p.add_argument('package');args=p.parse_args()
data=Path(args.package).read_bytes();info=package_info(data)
title=data[88:152].split(b'\0',1)[0].decode('utf-8')
text='// Generated from a pre-signed package; contains no private key.\n'
for name,value in [('title',title),('packageBase64',base64.b64encode(data).decode()),('infoHex',info.hex())]:
 text+=f'export const {name}={json.dumps(value,ensure_ascii=False)};\n'
(ROOT/'src'/'example.ts').write_text(text,encoding='utf-8')
print(f'bundled {len(data)} bytes: {title}')

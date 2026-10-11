"""Prepare a weight-500 Noto Sans SC subset for lv_font_conv (requires fontTools).

Subset before instantiating the variable font to keep this build step small.
Hangul is supplied separately to lv_font_conv by -KoreanFont.
"""
import argparse
import csv
from pathlib import Path
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

parser=argparse.ArgumentParser()
parser.add_argument('font',type=Path)
parser.add_argument('output',type=Path)
args=parser.parse_args()
csv_path=Path(__file__).resolve().parents[2]/'components/ui/i18n/strings.csv'
with csv_path.open(encoding='utf-8-sig',newline='') as f:
    texts=[v for row in csv.DictReader(f) for key,v in row.items() if key!='key']
chars=set(''.join(texts)) | set(map(chr,range(32,127)))
font=TTFont(args.font)
cmap=font.getBestCmap()
required={ord(c) for c in chars if ord(c)>=32 and not 0xAC00<=ord(c)<=0xD7AF}
missing=required-set(cmap)
if missing: raise ValueError(f'Missing code points: {sorted(missing)}')
subsetter=subset.Subsetter();subsetter.populate(unicodes=required);subsetter.subset(font)
if 'fvar' in font: font=instantiateVariableFont(font,{'wght':500},inplace=True)
args.output.parent.mkdir(parents=True,exist_ok=True)
font.save(args.output)
print(f'Prepared {len(required)} glyphs at weight 500: {args.output}')

"""Crude PDF text extractor for reading the hardware schematic without poppler.

Inflates every FlateDecode stream and pulls the literal strings out of the text
operators. Good enough to grep a schematic for a part number or a net name;
not a general-purpose PDF parser (no encoding tables, no ordering guarantees).

Usage: python pdf_text.py <file.pdf> [pattern]
"""
import re
import sys
import zlib

STREAM = re.compile(rb"stream\r?\n")
LITERAL = re.compile(rb"\((?:\\.|[^()\\])*\)", re.S)


def streams(data):
    for m in STREAM.finditer(data):
        start = m.end()
        end = data.find(b"endstream", start)
        if end < 0:
            continue
        try:
            yield zlib.decompress(data[start:end])
        except zlib.error:
            yield data[start:end]


def main():
    path = sys.argv[1]
    data = open(path, "rb").read()
    words = []
    for chunk in streams(data):
        for lit in LITERAL.findall(chunk):
            words.append(lit[1:-1].decode("latin-1"))
    text = " ".join(words)
    if len(sys.argv) > 2:
        pat = re.compile(sys.argv[2], re.I)
        for hit in pat.finditer(text):
            lo = max(0, hit.start() - 120)
            print(repr(text[lo:hit.end() + 120]))
            print("-" * 60)
    else:
        print(text)


if __name__ == "__main__":
    main()

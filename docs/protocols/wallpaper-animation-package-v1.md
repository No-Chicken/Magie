# EEPaki Animation Package v1 (EEPA)

Status: frozen byte-level contract. This document is normative for the EEPA
encoder, firmware validator, offline conformance utility, and Flutter handoff.

All multibyte fields are unsigned little-endian. CRC is CRC-32/ISO-HDLC:
polynomial `0x04C11DB7` (reflected `0xEDB88320`), initial `0xffffffff`, input
and output reflected, final XOR `0xffffffff`, and no augmented zero bytes.
`CRC32(data)` below means those exact parameters. No native structure padding
is serialized.

## Global limits and pixels

`EEPA` is ASCII bytes `45 45 50 41`, version 1. Pixels are RGB565 little-endian,
row-major, top-to-bottom and left-to-right, on an exact 466 x 466 canvas
(`434312` decoded bytes). Tiles are 16 x 16, in a 30 x 30 grid and indexed
`tile_y * 30 + tile_x` from 0 through 899. Right and bottom edge tiles are 2
pixels wide/high. A package has 2..120 frames, at most 5,242,880 bytes, each
frame is at least 100 ticks, and total duration is at most 12,000 ticks.
One tick is 1/1200 second; this bounds nominal playback at 12 FPS and 10 s.

The first frame is the only keyframe and includes exactly all 900 tiles. Every
later frame is a nonempty delta applied to the previous fully decoded frame.
Flags and reserved bytes not defined below must be zero. The parser rejects
truncation, trailing bytes, unaligned record offsets, nonzero alignment padding,
overlapping/unsorted records and tiles, and all noncanonical values.

## Fixed 64-byte header

| Offset | Size | Field | Required value/rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPA` |
| 4 | 1 | format version | 1 |
| 5 | 1 | pixel format | 1 = RGB565_LE |
| 6 | 1 | tile width | 16 |
| 7 | 1 | tile height | 16 |
| 8 | 2 | width | 466 |
| 10 | 2 | height | 466 |
| 12 | 2 | frame count | 2..120 |
| 14 | 2 | directory entry bytes | 20 |
| 16 | 4 | total duration ticks | sum of entries, <=12000 |
| 20 | 4 | directory offset | 64 |
| 24 | 4 | payload offset | `64 + frame_count * 20` |
| 28 | 4 | total length | exact package length, <=5242880 |
| 32 | 4 | flags | 0 |
| 36 | 4 | header CRC | `CRC32(bytes[0..35])` |
| 40 | 24 | reserved | all zero |

## Directory and records

The directory starts at offset 64 and has one 20-byte entry per frame.

| Offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 4 | record offset | payload or later, four-byte aligned |
| 4 | 4 | record length | nonzero exact tile-record extent |
| 8 | 2 | duration ticks | >=100 |
| 10 | 2 | flags | frame 0 exactly bit0=1; later frames exactly 0 |
| 12 | 2 | changed tiles | frame 0=900; later 1..900 |
| 14 | 2 | reserved | 0 |
| 16 | 4 | decoded CRC | CRC32 of resultant complete 434312-byte frame |

Directory entries are strictly increasing and non-overlapping. The first record
begins at `payload_offset`; only 0..3 zero alignment bytes may occur between
records. The last record ends exactly at `total_length`; no trailing bytes exist.
Each frame record contains exactly `changed tiles` tile records in ascending tile
index order:

| Offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 2 | tile index | 0..899, strictly increasing |
| 2 | 1 | codec | 1 = RGB565 PackBits |
| 3 | 1 | reserved | 0 |
| 4 | 2 | decoded pixels | exact actual tile width * height |
| 6 | 2 | encoded bytes | nonzero, following RLE byte count |
| 8 | N | encoded bytes | exactly one complete PackBits stream |

PackBits control `00..7f` is a literal run of `control+1` RGB565 little-endian
pixels. Control `80..ff` is a repeat run of `(control & 0x7f)+1` copies of its
single following RGB565 little-endian pixel. Both inputs and outputs must be
fully consumed: output is exactly the declared tile-pixel count. The canonical
encoder emits repeat form for every same-pixel run of length >=2, literal form
otherwise, with maximal runs capped at 128 pixels; tile records are ascending.

## Canonical two-frame fixture

`eepa-two-frame-valid.bin` is deterministic: frame 0 has 900 black (`0000`)
tiles; frame 1 changes tile 0 to RGB565 red (`00 f8`). Both durations are 100
ticks. Each regular black tile is two 128-pixel repeat tokens; edge dimensions
are encoded by the same canonical rule. Rebuild with:

```powershell
python esp32/tools/wallpaper-animation/eepa_conformance.py build-fixture --output esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin
```

The companion bad-frame-CRC fixture changes only frame 1's directory CRC. The
bad-RLE fixture changes its first PackBits control, preserving outer layout so
validation reaches the RLE failure.

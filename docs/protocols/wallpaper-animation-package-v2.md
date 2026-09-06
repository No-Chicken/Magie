> 历史文档：本文件描述 main 合并前的 EEPA/SPIFFS/独立 Launcher 实现。2026-09-06 起当前固件按用户决定采用 main UI、EEGF/EENV 和裸 asset_store；现行合同见 [main 实现合同](../handover/2026-09-06-main-compressed-animation-app-brief.md)，集成取舍见 [清单](../handover/2026-09-06-main-alignment-inventory.md)。旧协议不进入当前固件运行时。

# EEPaki Wallpaper Animation Package v2

Status: current normative animation-package contract. Only version 2 is
accepted; legacy animation packages are not decoded, converted, or migrated.

All multibyte integers are unsigned little-endian. CRC-32/ISO-HDLC uses the
reflected polynomial `0xedb88320`, initial and final XOR `0xffffffff`, reflected
input/output, and no augmented zero bytes. Serialized structures contain no
native padding.

## Fixed image and package limits

- magic `EEPA`, format version 2, pixel format 1 (`RGB565_LE`);
- 466 x 466 pixels, row-major, stride 932, exactly 434,312 bytes per frame;
- 2 through 12 complete independent frames;
- at least 100 ticks per frame, at most 12,000 total ticks, 1,200 ticks/second;
- at most 5,242,880 bytes per package;
- no compression, deltas, partial frames, padding, gaps, or trailing bytes.

## 64-byte header

| Offset | Size | Field | Required value or rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPA` |
| 4 | 1 | version | 2 |
| 5 | 1 | pixel format | 1 (`RGB565_LE`) |
| 6 | 2 | reserved | zero |
| 8 | 2 | width | 466 |
| 10 | 2 | height | 466 |
| 12 | 2 | frame count | 2..12 |
| 14 | 2 | directory entry bytes | 16 |
| 16 | 4 | total duration ticks | exact entry sum, <=12,000 |
| 20 | 4 | directory offset | 64 |
| 24 | 4 | payload offset | `64 + frame_count * 16` |
| 28 | 4 | total length | exact package length |
| 32 | 4 | frame bytes | 434,312 |
| 36 | 4 | header CRC32 | `CRC32(bytes[0..35])` |
| 40 | 24 | reserved | all zero |

## 16-byte frame directory entry

The directory starts at byte 64 and contains exactly `frame_count` entries.

| Entry offset | Size | Field | Required value or rule |
| ---: | ---: | --- | --- |
| 0 | 4 | frame offset | canonical formula below |
| 4 | 4 | frame length | 434,312 |
| 8 | 2 | duration ticks | >=100 |
| 10 | 2 | reserved | zero |
| 12 | 4 | frame CRC32 | CRC32 of all frame bytes |

For zero-based frame index `i`:

```text
payload_offset = 64 + frame_count * 16
frame_offset(i) = payload_offset + i * 434312
total_length = 64 + frame_count * 16 + frame_count * 434312
```

The payload begins immediately after the directory. Each frame is one complete
row-major RGB565_LE image. Every formula, reserved field, duration, header CRC,
and frame CRC must validate before the package can be committed or displayed.
Any mismatch fails closed.

## Deterministic conformance fixture

`esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin` is exactly
868,720 bytes. Frame 0 is black. Frame 1 begins with red RGB565 pixel bytes
`00 f8`; every other byte is zero. Both entries use 100 ticks, and frame 1
starts at byte 434,408. The standard-library tool builds and inspects it:

```powershell
python esp32/tools/wallpaper-animation/eepa_conformance.py build-fixture --output esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin
python esp32/tools/wallpaper-animation/eepa_conformance.py inspect esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin
```

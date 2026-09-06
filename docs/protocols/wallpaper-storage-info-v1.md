> 历史文档：本文件描述 main 合并前的 EEPA/SPIFFS/独立 Launcher 实现。2026-09-06 起当前固件按用户决定采用 main UI、EEGF/EENV 和裸 asset_store；现行合同见 [main 实现合同](../handover/2026-09-06-main-compressed-animation-app-brief.md)，集成取舍见 [清单](../handover/2026-09-06-main-alignment-inventory.md)。旧协议不进入当前固件运行时。

# EEPaki Wallpaper Storage Info v1

Wallpaper Storage Info extends the frozen Wallpaper Transfer v1/v2 service
without changing Control, Data, Status, Capabilities, Device Info, advertising,
or transfer negotiation. Its UUID is
`A7E50006-7D3B-4F62-8A71-42E0C6B2E001`. It supports Read and Notify with an
independent CCCD and requires the encrypted, MITM-authenticated Owner. Existing
clients may ignore it and continue transferring normally.

Storage Info is an advisory snapshot. The device refreshes its cache after
initialization and storage-changing transfer/delete/reset events. Updating the
cache succeeds even when no client subscribes, and a missed notification is not
a transfer failure. Admission at BEGIN always rechecks repository geometry and
transaction state rather than trusting a previously published snapshot.

All multibyte values are unsigned little-endian. CRC-32/ISO-HDLC uses reflected
polynomial `0xEDB88320`, init/final XOR `0xffffffff`, reflected input/output and
no augmented zeros. Storage Info is exactly 56 bytes:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | ASCII `EEPS` |
| 4 | 1 | schema 1 |
| 5 | 1 | flags: bit 0 geometry valid, bit 1 reservation active, bit 2 cleanup pending; bits 3..7 zero |
| 6 | 2 | total length 56 |
| 8 | 4 | total bytes |
| 12 | 4 | used bytes |
| 16 | 4 | free bytes |
| 20 | 4 | eligible reclaimable bytes, excluding the selected/protected item |
| 24 | 4 | maximum acceptable object bytes |
| 28 | 4 | reserve bytes, exactly 65536 |
| 32 | 4 | staging expected bytes, zero without an active reservation |
| 36 | 4 | committed manifest blob bytes |
| 40 | 8 | manifest generation |
| 48 | 2 | custom item count |
| 50 | 2 | custom item limit, exactly 8 |
| 52 | 4 | `CRC32(bytes[0..51])` |

All counters are calculated internally as unsigned 64-bit values. Encoding is
atomic and fails if any 32-bit wire counter would overflow. The maximum single
object remains 5242880 bytes and admission preserves exactly 65536 bytes. The
production V1 storage partition reports 7 MiB and the S3 v2 partition reports
23 MiB, but firmware derives these values only from mounted blob-store geometry
and does not branch on a board or flash profile.

When admission needs space, the repository publishes and reads back a durable
victim-free manifest before unlinking the shortest sufficient oldest-to-newest
FIFO prefix, skipping the selected item. An unlink failure after that durable
point leaves cleanup pending and never resurrects a victim after reboot. A full
eight-item manifest is unchanged at BEGIN when byte space is sufficient; COMMIT
then replaces the oldest eligible item atomically.

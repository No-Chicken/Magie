# TinyRT ESP32 port host regressions

This suite compiles the production `tinyrt_port.c` and `bsp_app_storage.c` on Windows.
NVS, the flash partition API, FreeRTOS and PSA entry points are modeled. SHA-256
uses Windows BCrypt, and CRC uses the exact IDF 6.1
`components/esp_rom/linux/esp_rom_crc.c` implementation. These are host tests,
not evidence of physical flash or NVS power-failure behavior.

## Coverage and results

- Port: 131 checks, including unknown dirty bytes on all 16 pages; valid
  ACTIVE/FULL/FREEING page headers; bad CRC, unknown state, partial header,
  old/new format versions, reserved bytes; read errors; failed reinitialization;
  no writes or NVS calls when the medium is rejected.
- Empty load and 600 distinct missing-app clears create no namespace and open no
  READWRITE handle.
- Save/load/clear round trips include signed values, 600 save/clear app cycles
  using exactly one namespace, preservation of another app, forced hash
  collisions, malformed blobs and I/O errors. One save writes one blob and no
  independent identity string.
- BSP: the complete eight-partition layout must be declared, including 5 MiB
  assets and the 4992 KiB package store. Separate cases reject the old 9 MiB
  layout, missing app partitions, overlaps, duplicates, incorrect sizes/chips/
  erase granularity, encryption and readonly flags before any I/O or dynamic
  registration. The valid layout exercises last-byte reads and final-sector
  writes/erases, with out-of-range operations rejected without touching flash.
- Expansion suite: 12 CTest cases, including the unchanged port regression.
  All writes in BSP tests target mocks; no device is involved.
- Read-only memory stats: internal and PSRAM queries use their distinct 8-bit
  heap capabilities and work before storage initialization. Missing heap data
  overwrites previous values with zero; null output is rejected without heap
  queries. Each capability uses one heap-info query for free and largest bytes;
  an injected allocation release cannot mix the old free count with a later,
  larger free block. The six values together are not an atomic snapshot.
- The original production port failed 70 of 122 initial checks; see
  archived red/green host logs outside the published source tree. More assertions
  execute after the new blob format exists, so RED and GREEN totals differ.

## Reproduce

From the repository root in an x64 MSVC 18 tools terminal, after `chcp 65001`:

```bat
cmake -S esp32/tests/tinyrt/port -B build/tinyrt-port -G Ninja -DIDF_PATH=<IDF-6.1-source>
cmake --build build/tinyrt-port
ctest --test-dir build/tinyrt-port -V
```

Repeat with `-B build/tinyrt-port-asan -DPORT_ASAN=ON` for AddressSanitizer.
Supply the IDF source path explicitly with `-DIDF_PATH`; no machine path is assumed.

## Deliberate fail-closed policy

Before NVS initialization, every 4096-byte page must be entirely erased, or its
32-byte header must have ACTIVE/FULL/FREEING state, version `0xfe`, 19 erased
reserved bytes and correct header CRC. CRC is
`esp_rom_crc32_le(0xffffffff, header + 4, 24)`; state is excluded. A known
sequence-zero/version-`0xfe` header has CRC `0xb9ba2d84`, independently
computed with Python `zlib.crc32(header[4:28], 0xffffffff)`.

Any unrecognized nonempty page, even beside valid NVS pages, prevents NVS from
being called. A torn initial header, older/newer version, corrupt-state page or
read failure may make the platform unavailable after power loss. This is
intentional: the port preserves the medium instead of automatically erasing it.
Recognized page headers establish NVS format ownership, not entry integrity;
normal entry recovery and garbage collection are still performed by IDF NVS
and may write. A fully blank, explicitly reserved app_data partition may be
initialized normally.

## KV format

All applications share namespace `tinyrt_v1`. A key is `a` followed by the
first seven SHA-256 bytes in lowercase hex (15 characters). The single
104-byte blob is little endian:

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | `TKV2` magic (`0x32564b54`) |
| 4 | 32 | Full application ID, NUL terminated and zero padded |
| 36 | 4 | 16-bit presence mask |
| 40 | 64 | Sixteen signed 32-bit values |

Load and clear first open READONLY; a missing namespace/key is empty/success.
Clear only opens READWRITE after a matching valid record exists, and erases
that key. Save checks any existing record identity before writing one blob.
A hash collision returns CONFLICT without a write; malformed data fails
closed. Keys can be reclaimed through NVS garbage collection without allocating
per-app namespaces. The old experimental per-app namespace scheme is not
migrated or erased.

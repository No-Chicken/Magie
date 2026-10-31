# Shared main EEGF conformance fixtures

`main-eegf/` is a byte-for-byte copy of the APP repository's
`test/fixtures/main_eegf/`. The copied manifest pins the firmware encoder source
commit and encoder versions. `main-eegf.provenance.json` records SHA-256 and
length for all source files.

Run `esp32/tests/host/run.cmd` from PowerShell; it accesses no device.

`eegf_byte_conformance` checks source hashes, all manifest records, canonical
EEGF layout and padding, per-frame durations, decompressed RGB565 hashes, JPEG
dimensions, and byte equality against banks rebuilt by the current firmware
`esp32/tools/internal/eegf.py`. The transparent GIF includes disposal methods 2/3
and independently recorded composited frame hashes.

EENV tests cover image/animation kind, complete UTF-8 name truncation within
the 47-byte limit, zero padding, and envelope-plus-bank asset bytes. Control
checks cover asset START target 1, block VERIFY CRC32, FINISH and the
corresponding ACK received-byte counters.

The native reader links the production `gif_bank.c` and opens all five positive
fixtures, checking dimensions, every frame pointer/length, durations,
end-of-range access, and exactly-once mmap release. Negative fixture rejection
belongs to the manifest-specified full-file or decode layer: offset 1 and missing
final padding are not claimed to fail native `gif_bank_open`, and decoded-size
mismatch is checked after zlib decoding.

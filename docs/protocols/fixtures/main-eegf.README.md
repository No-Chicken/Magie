# Shared main EEGF conformance fixtures

`main-eegf/` is a byte-for-byte copy of the APP repository's
`test/fixtures/main_eegf/`. The copied manifest pins firmware encoder source
commit `f2dce4122837a525c0b93ac95444d2370748e1f5` and encoder versions.
`main-eegf.provenance.json` records SHA-256 and length for all 15 source files,
including the source GIF and manifest, which the upstream fixture list omits.

Run `esp32/tests/integration/eegf-conformance.test.ps1` from PowerShell.
It needs the existing Python Pillow/NumPy packages and the same CMake/MinGW
host toolchain as the other firmware integration tests. It installs nothing
and accesses no device. Build outputs stay under `esp32/.cache/`.

The Python test checks source hashes, all upstream manifest records, canonical
EEGF layout and padding, per-frame durations, decompressed RGB565 hashes,
JPEG dimensions, and byte equality against five banks rebuilt by the current
firmware `esp32/tools/internal/eegf.py`. The transparent GIF includes disposal methods 2/3
and three independently recorded composited frame hashes. The 466-pixel bank
also compares decoded pixel hashes with generated source images.

EENV tests cover image/animation kind, complete UTF-8 name truncation within
the 47-byte limit, zero padding, and envelope-plus-bank asset bytes. APP's
complete-character truncation is compatible with the firmware field layout;
it intentionally avoids the partial UTF-8 tail produced by blindly slicing
47 bytes in the current PC helper. Control checks cover asset START target 1,
block VERIFY CRC32, FINISH and the corresponding ACK received-byte counters.

The native reader links the actual production `gif_bank.c` and opens all
five positive fixtures, checking dimensions, every frame pointer/length,
durations, end-of-range access, and exactly-once mmap release. Negative
fixture rejection belongs to the manifest-specified full-file or decode
layer: offset 1 and missing final padding are not claimed to fail native
`gif_bank_open`, and decoded-size mismatch is checked after zlib decoding.

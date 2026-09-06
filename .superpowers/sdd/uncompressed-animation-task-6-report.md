# Task 6 report — raw EEPA v2 conformance

## Scope

- Baseline: `029e7cd`
- Target commit: `test: freeze raw EEPA v2 conformance`
- No device erase, flash, upload, or persistent-data mutation was performed.

## TDD evidence

RED was observed after rewriting `tests/host/eepa_conformance_test.py` and the
architecture assertions, before replacing the conformance utility:

- 11 tests: 1 old trace test passed accidentally, 8 failed, 2 errored.
- Expected missing-v2 evidence included absent `info["version"]`, unsupported
  `frame_count=12` fixture API, version 1 still accepted, missing new negative
  variants, and Capabilities max frames `120 != 12`.
- `source-integrity.test.ps1` separately failed on its stale required path
  `docs/protocols/wallpaper-animation-package-v1.md` before its current routing
  was migrated.

GREEN evidence:

- `python tests/host/eepa_conformance_test.py -v`: 11/11 passed.
- `tests/porting/wallpaper-animation-conformance.test.ps1`: passed.
- `tests/architecture/wallpaper-animation-performance.test.ps1`: passed.
- `tests/architecture/wallpaper-value-contract.test.ps1`: passed.
- `tests/architecture/project-structure.test.ps1`: passed.
- `tests/architecture/launcher-wallpaper-layering.test.ps1`: passed.
- `tests/porting/source-integrity.test.ps1`: passed, including byte-for-byte
  fixture, trace, and uploader dry-run rebuilds.
- `tests/run-tests.ps1 -Suite all`: `count=35 failures=0`.
- `git diff --check`: exit 0; only existing autocrlf notices were printed.

## Authoritative shared fixtures

All paths are relative to `esp32/`.

| Path | Bytes | SHA-256 |
| --- | ---: | --- |
| `tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin` | 868,720 | `af6becd9ecef3dbf89dcb4d8949e5d4b8ed85db45b724bc93d2d831f64c92f8f` |
| `tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin` | 868,720 | `3e3a4cdf7cda0ff558850a25ade8c5906638b4193aea80f1931298c5d850a2fd` |
| `tests/fixtures/wallpaper-animation/transfer-v2-golden.json` | 3,438,521 | `75f7deedee8f6d0a88e43c6da1eebf027d7d4f04b7d3fbd4a033efd88cc0ec86` |

The valid package is EEPA version 2 with a 64-byte header, two 16-byte
directory entries, payload offset 96, two 434,312-byte raw frames, 200 total
ticks, and exact total length 868,720. Frame 1 starts at 434,408. Frame 0 is
black; frame 1 starts with RGB565_LE red bytes `00 f8` and is otherwise black.
The package SHA-256 is the same as the valid fixture hash above.

The generator was run twice over all three tracked files. Lengths and SHA-256
values were identical. `verify-trace` recomputed all 4,530 wire values, and the
uploader dry-run output was byte-identical to the tracked golden JSON.

## Residual audit

Current protocol, tool, component production, README, fixture, and routing
paths contain no legacy animation-package behavior. The old package document
and bad-RLE fixture were deleted. Remaining retired token text appears only in
negative architecture deny lists that reject reintroduction. The dated 2026-08-07
handoff and 2026-08-25 report retain their historical facts unchanged and now
carry an explicit historical/non-normative/superseded banner; current tests and
tooling no longer route through them.

## Remaining coordination risk

The companion application must consume these exact three committed fixtures
and update its raw EEPA v2 encoder/inspector before cross-repository acceptance.

## Independent review amendments

Three Important findings were closed with a second TDD cycle:

1. The C production-parser Host executable now receives the two tracked binary
   fixture paths from CMake/CTest. RED was the old runner exiting with usage
   because it supplied no paths. GREEN directly validates the tracked valid
   directory, exact 868,720-byte shape, offsets 96/434,408, 100-tick durations,
   complete frame bytes, and the tracked bad fixture's frame-read CRC failure.
2. `wallpaper-rebind-contract.test.ps1` no longer reads the historical
   2026-08-07 handoff. RED listed the companion facts absent from the current
   normative rebind document. Those exact byte/endian/order/authority facts now
   live in `docs/protocols/wallpaper-rebind-v1.md`; the gate also scans current
   tests and rejects references to any handoff marked historical/non-normative.
   The 2026-08-29 integration handoff is marked historical/non-normative and its
   takeover note now routes to the current raw v2 contracts without changing
   the rest of its historical facts.
3. Python 3.7 compatibility RED caught `Path.write_text(newline=...)`; a source
   audit also found the Python 3.9 `list[bytes]` annotation. The tool now uses
   `Path.open(..., newline='\n')` and `typing.List[bytes]`. No Python 3.7 runtime
   is installed locally (launcher exposes only 3.12), so compatibility evidence
   is `ast.parse(..., feature_version=(3, 7))` plus explicit AST rejection of
   the incompatible write keyword and built-in generic annotations, followed by
   real build/inspect/make-trace/verify CLI execution.

Final cumulative verification after all review amendments:

- Production C parser custom target and CTest: passed against both tracked
  binary fixtures.
- Python conformance: 13/13 passed.
- Rebind, source-integrity, animation performance/value/conformance gates:
  passed.
- Full `tests/run-tests.ps1 -Suite all`: 35/35 passed.
- Regenerating the valid package, bad-frame-CRC package, and transfer golden in
  place preserved all three byte lengths and SHA-256 values listed above;
  `verify-trace` passed for all 4,530 frames.
- `git diff --check`: exit 0 (only autocrlf notices).

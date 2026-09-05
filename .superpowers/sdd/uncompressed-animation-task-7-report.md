# Task 7 Report: Raw EEPA v2 final firmware verification

Date: 2026-08-31 (Asia/Shanghai)

Scope: verification and evidence at firmware HEAD
`d0afe932edc195b1ba7b4f022c041c825f8f42c6`. This includes the independently
reviewed build-provenance fix `d0afe93`; no firmware runtime code was modified
by Task 7. Nothing was pushed, merged, staged, erased, or flashed.

## 1. Repository verification

Working directory:
`C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev\esp32`

Commands:

```powershell
git diff --check
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/run-tests.ps1 -Suite all
```

Results:

- `TASK7_DIFF_EXIT=0`
- `EEBADGE_TESTS_OK suite=all count=35 failures=0`
- `TASK7_SUITE_EXIT=0`
- No assertion failure or external-dependency stop occurred in this run.
- Host coverage included the raw v2 package/parser, three-slot player,
  repository reset/recovery, Transfer v2, BLE lifecycle, UI ownership,
  navigation, BSP/profile, source-integrity, device-safety, and build-contract
  gates.

The final `git diff --check` after both builds also exited 0. Git printed only
the pre-existing LF-to-CRLF warnings for the progress/report files and the two
known rebind files.

## 2. Clean ESP-IDF 5.5.4 builds

Both profiles were rebuilt serially with repository wrappers and `-Clean`.
No older build artifact was used as evidence.

Commands:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Board eebadge_v1 -Clean
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Board eebadge_s3 -Clean
```

Locked environment:

- ESP-IDF tag: `v5.5.4`
- ESP-IDF commit: `735507283d5b2f9fb363a1901172dbd9e847945d`
- target: `esp32s3`
- Python in the locked environment: `3.12.5`
- toolchain: `xtensa-esp-elf esp-14.2.0_20260121`, GCC 14.2.0

Exact Windows process overrides used for both accepted builds:

```text
CCACHE_DISABLE=1
PYTHONUTF8=1
PYTHONIOENCODING=utf-8
CPLUS_INCLUDE_PATH=C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev\esp32\.toolchain\espressif\tools\xtensa-esp-elf\esp-14.2.0_20260121\xtensa-esp-elf\xtensa-esp-elf\include\c++\14.2.0\xtensa-esp-elf\esp32s3\no-rtti
```

`IDF_CCACHE_ENABLE` was removed before starting each wrapper. ESP-IDF's
`export.ps1` re-exported `IDF_CCACHE_ENABLE=1` from its installed ccache tool
record, so CMake still installed the ccache launcher; the official
`CCACHE_DISABLE=1` override made every invocation bypass the cache. This is
the precise meaning of “ccache disabled” for these wrapper runs.

The first V1 attempt was rejected before compilation and is not build
evidence. The host Python locale was `cp936`; captured Chinese output from the
i18n generator became replacement characters and `idf.py` raised
`UnicodeEncodeError` while writing them to its GBK output stream. Enabling
Python UTF-8 fixed that environmental output path. Also, setting the Click
boolean environment variable `IDF_CCACHE_ENABLE=0` had incorrectly enabled
the option because non-empty text is truthy; the accepted runs removed it
before the wrapper and relied on `CCACHE_DISABLE=1` after IDF export.

### eebadge_v1

- wrapper result: `EEBADGE_BUILD_OK`, exit 0
- board geometry: 16 MiB flash, `partitions/partitions_16mb.csv`
- app partition: offset `0x10000`, size `0x800000` (8 MiB)
- storage partition: offset `0x810000`, size `0x700000` (7 MiB)
- app image: 4,366,672 B (`0x42a150`)
- app headroom: 4,021,936 B (`0x3d5eb0`, 48%)
- app SHA-256: `cc23d9984c26f97303dd96811c05946753584e57ba46dffc66511f265a5ad78f`
- ELF SHA-256: `41eb58179897b2770d319eb3174a140c6a24e776f41636f14cc9a280938bfa07`
- bootloader SHA-256: `40e61df543ac607c7600aa345fbe91b89192e28a6678772b5433c563c9fc6e08`
- partition table SHA-256: `d3e6663d9cbd407623c82f215df58a5c9bd1e353fd937ad519018c06fd9298fb`
- bootloader size/headroom: `0x5700`, `0x2900` (32%) free
- manifest: `esp32/artifacts/build-manifest-v1.json`
- manifest source digest:
  `98721b5a5700593070a49bb09d9ed77b1681c87c66bde7c08f15d217fb4cf833`
- manifest UTC: `2026-08-30T21:35:26.6407353Z`

### eebadge_s3

- wrapper result: `EEBADGE_BUILD_OK`, exit 0
- board geometry: 32 MiB flash, `partitions/partitions_32mb_v2.csv`
- app partition: offset `0x10000`, size `0x800000` (8 MiB)
- storage partition: offset `0x810000`, size `0x1700000` (23 MiB)
- app image: 4,332,464 B (`0x421bb0`)
- app headroom: 4,056,144 B (`0x3de450`, 48%)
- app SHA-256: `08fc85304f3c87203f7ed1d830142b46f9b8e208dced5a0116dfe40c36309a42`
- ELF SHA-256: `4e70158ee9b29bcd42238b9677030bace5054eebb57a38e9e507b4aa314e4a95`
- bootloader SHA-256: `d5b696d7ce94dec491a9acd3092dd6d9253654f9a509e4574f728e75a2ac42b5`
- partition table SHA-256: `1b7199523f52aa473d1c588b5e9503a1675c612c81d793983c99ee84ce257037`
- bootloader size/headroom: `0x5700`, `0x2900` (32%) free
- manifest: `esp32/artifacts/build-manifest-s3.json`
- manifest source digest:
  `98721b5a5700593070a49bb09d9ed77b1681c87c66bde7c08f15d217fb4cf833`
- manifest UTC: `2026-08-30T21:39:57.3730494Z`

The identical source digest in both freshly published manifests proves the
wrapper's source-stability check accepted the same filesystem snapshot for
both profiles. The S3 dependency resolver reported updating its profile lock,
but the resulting bytes did not change the Git diff.

### Build-provenance regression and verified resolution

Final manifest revalidation did not remain valid:

- manifest digest (both profiles):
  `ac4fdb7817eff2b6ce5597b25debf5fc98de0ce8384e5257ebb185e7b99c29c7`
- repeated current digest:
  `5ec09b805932831f90a6766d1b1e6350d121f1e8cdae950962492a73cd77fae0`
- validator result:
  `Build manifest provenance does not match the current source`

The current digest input is exactly 420 files: 417 tracked files plus three
Git-ignored files, `components/ui/common/lv_i18n.c`,
`components/ui/common/lv_i18n.h`, and
`tools/wallpaper-animation/__pycache__/eepa_conformance.cpython-312.pyc`.
The digest implementation recursively hashes raw filesystem bytes and does
not exclude Python caches or the two generated i18n files; it is also
line-ending sensitive. Repeated evaluation is deterministic while that file
set is fixed, but the provenance scope is not limited to stable source input.
Excluding only the Python cache produces a different digest
(`674ad2f692b9812145e94a64d035b79dc1501900bb36ff5ab9460beb683682f3`),
so the cache is a confirmed scope defect but does not by itself reconstruct
the historical manifest digest.

This was a build-workflow regression, not evidence that tracked firmware
source changed. Commit `d0afe932edc195b1ba7b4f022c041c825f8f42c6`
fixed `Get-EEBadgeSourceDigest` in `esp32/tools/common.ps1` so that digest input
is limited to Git-tracked and non-ignored untracked source, and added the
adversarial regression to `esp32/tests/workflow/build-contract.test.ps1`.
The fix passed the full 35-test suite and an independent 0 Critical / 0
Important / 0 Minor review.

After that fix, both board profiles were rebuilt from clean directories using
the same locked environment. Each new manifest validated immediately after
its build, then both validated together after the S3 build. Manifest digest,
current digest, and two repeated current calculations all matched exactly:
`98721b5a5700593070a49bb09d9ed77b1681c87c66bde7c08f15d217fb4cf833`.
Both manifests bind firmware commit
`d0afe932edc195b1ba7b4f022c041c825f8f42c6` and seven artifact records. The
provenance blocker is therefore resolved; the hashes above are the final
accepted build evidence and supersede the pre-fix hashes.

## 3. Firmware-owned conformance fixtures

Commands:

```powershell
python tools/wallpaper-animation/eepa_conformance.py inspect tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin
python tools/wallpaper-animation/eepa_conformance.py inspect tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin
python tools/wallpaper-animation/eepa_conformance.py verify-trace tests/fixtures/wallpaper-animation/transfer-v2-golden.json
```

Results:

- valid package: inspect exit 0; EEPA v2, RGB565 format 1, 466x466,
  stride 932, 2 frames, 434,312 B/frame, 200 total ticks, payload offset 96,
  total length 868,720 B
- valid package SHA-256:
  `af6becd9ecef3dbf89dcb4d8949e5d4b8ed85db45b724bc93d2d831f64c92f8f`
- bad-frame fixture: inspect exit 1 as required, with
  `EEPA_INSPECT_ERROR: frame 1 CRC32 mismatch`
- bad-frame fixture SHA-256:
  `3e3a4cdf7cda0ff558850a25ade8c5906638b4193aea80f1931298c5d850a2fd`
- trace: verify exit 0; 4,530 Transfer v2 frames; referenced package SHA-256
  matches the valid fixture
- trace file SHA-256:
  `75f7deedee8f6d0a88e43c6da1eebf027d7d4f04b7d3fbd4a033efd88cc0ec86`

### Companion-app cross-repository check

The companion worktree was clean at final commit
`5f7b5dd docs: finalize EEPA v2 review evidence`. Its implementation review
fix was `aefb591`, its legacy-source gate was `601ae1b`, and the final Flutter
result was 834 passed / 6 skipped / 0 failed. The firmware repository
tool was then run directly against the companion app's final tracked files:

```powershell
python tools/wallpaper-animation/eepa_conformance.py inspect C:\Users\landin\.codex\worktrees\raw-v2-app-plan\EEBadge-APP\test\fixtures\wallpaper_animation\eepa-two-frame-valid.bin
python tools/wallpaper-animation/eepa_conformance.py inspect C:\Users\landin\.codex\worktrees\raw-v2-app-plan\EEBadge-APP\test\fixtures\wallpaper_animation\eepa-bad-frame-crc.bin
python tools/wallpaper-animation/eepa_conformance.py verify-trace C:\Users\landin\.codex\worktrees\raw-v2-app-plan\EEBadge-APP\test\fixtures\wallpaper_animation\transfer-v2-golden.json
```

Results matched the firmware-owned checks: valid inspect exit 0, bad frame CRC
inspect exit 1 with `frame 1 CRC32 mismatch`, and trace verify exit 0 with
4,530 frames. Per-file byte evidence:

| Fixture | Firmware length | App length | SHA-256 | Identical |
| --- | ---: | ---: | --- | --- |
| `eepa-two-frame-valid.bin` | 868,720 | 868,720 | `af6becd9ecef3dbf89dcb4d8949e5d4b8ed85db45b724bc93d2d831f64c92f8f` | yes |
| `eepa-bad-frame-crc.bin` | 868,720 | 868,720 | `3e3a4cdf7cda0ff558850a25ade8c5906638b4193aea80f1931298c5d850a2fd` | yes |
| `transfer-v2-golden.json` | 3,438,521 | 3,438,521 | `75f7deedee8f6d0a88e43c6da1eebf027d7d4f04b7d3fbd4a033efd88cc0ec86` | yes |

Thus the final companion and firmware conformance assets are byte-identical,
and the firmware authority accepts/rejects them with the same outcomes.

## 4. Device discovery and safety decision

Read-only candidate discovery:

```powershell
. .\tools\common.ps1
$candidates = @(Get-EEBadgeSerialCandidates)
```

Result: exactly one candidate, `COM4`, instance
`USB\VID_303A&PID_1001&MI_00\9&2A65875E&0&0000`. Windows described it only as
`USB serial device`; it did not expose a board-profile identity.

Doctor command:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/doctor.ps1 -Port COM4
```

Doctor result, exit 0:

```text
EEBADGE_DOCTOR_OK target=esp32s3 idf=ESP-IDF v5.5.4
EEBADGE_DEVICE_OK port=COM4 instance=USB\VID_303A&PID_1001&MI_00\9&2A65875E&0&0000
```

The repository doctor confirms the supported Espressif USB VID/PID and the
ESP32-S3 tool target. Its implementation does not identify whether the
connected hardware is `eebadge_v1` or `eebadge_s3`. That distinction is
material: V1 is 16 MiB with a 7 MiB storage range, while S3 is 32 MiB with a
23 MiB storage range. There was no separate trusted context that uniquely
selected a profile.

Safety outcome:

- NVS erase `0x9000/0x6000`: **NOT RUN**
- storage erase: **NOT RUN**
- bootloader/partition/app flash: **NOT RUN**
- full-chip erase: **NOT RUN** (forbidden by plan)
- user data/content changed: no

No `esptool erase-region`, `erase_flash`, or flash-wrapper command was issued.
The profile-ambiguity stop occurred before destructive partition parsing or
device mutation. If a profile is later established by trusted device context,
the exact CSV and freshly validated matching manifest must be re-read before
any erase/flash action.

## 5. Physical acceptance status

No physical BLE/raw-animation acceptance is claimed. Because no firmware was
flashed, these remain not run:

- Transfer v2 COMMITTED and upload timing
- 2-frame and 12-frame playback/loop timing
- CRC rejection and corrupt-item deletion/fallback
- disconnect recovery
- Wallpaper leave/re-enter behavior
- static Wallpaper and Launcher regression
- button/display/RTC/PMIC/reboot checks

## 6. Final source review

Commands:

```powershell
git status --short --branch
git log --oneline --decorate -8
git diff origin/main...HEAD -- components/bsp_eebadge/bsp_display.c components/ui/images components/ui/pages/ui_page_home.c
git diff --check
```

The inspected diff contains the already-integrated main-base BSP diagnostics,
static asset registration, and legacy Home deletion. It contains no raw EEPA
decoder/player implementation in BSP display or static image files. Animation
playback remains in `components/wallpaper_animation` and UI presentation.

Expected uncommitted working-tree entries were preserved and not staged:

- `.superpowers/sdd/progress.md`
- `.superpowers/sdd/uncompressed-animation-task-5-report.md`
- `.superpowers/sdd/uncompressed-animation-task-6-report.md`
- `.superpowers/sdd/uncompressed-animation-task-7-report.md` (this evidence report)
- `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c` (known CRLF noise)
- `esp32/tests/host/wallpaper_rebind_modal_test.c` (known CRLF noise)

Task7 repository, cross-repository fixture verification, both clean profile
builds, and final build-provenance validation are complete. Device acceptance
remains safely blocked on unambiguous board-profile identification and is
explicitly **NOT RUN**.

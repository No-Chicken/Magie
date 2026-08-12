# main / landin-dev hybrid integration handoff

## Handoff state

This document records the final automated evidence collected on 2026-08-12 for
the integration planned on 2026-08-11. The candidate before this documentation
checkpoint is:

| Item | Value |
|---|---|
| Worktree | `C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev` |
| Branch | `codex/integrate-main-dev-hybrid` |
| Candidate | `75acc35d06d4dc631aadc2cb0867cc9978a86ecb` |
| `origin/main` | `4607e3aed1e18c39fee147a89a2b85a9c7550782` |
| `origin/landin-dev` | `42b58821b3ab2f9824b03448c97286295c3a1f6a` |
| Animated fixed tip | `0f5b59bfd6de6051604ea00d82417166ebcd0aed` |
| Rebind fixed tip | `0256c02b292109ae31419ad97f32296f7e45a74a` |
| ESP-IDF | `v5.5.4`, commit `735507283d5b2f9fb363a1901172dbd9e847945d` |
| LVGL | `9.5.0` |

No push, pull request, merge into `landin-dev`, branch deletion, or worktree
cleanup was performed. The branch remains local for the user's integration
choice.

## Why this is a semantic reconstruction

`landin-dev@42b5882` originally imported the typed application/runtime feature
set. Main later applied
`9154b535dccc44b19bcb6fce51d3ab267e3c86c2` (`Revert "merge: import demo
apps onto main ui framework"`), which removed that functionality, then added
the V1 BSP, LVGL 9.5 Home/Sheet and `svc` work through `4607e3a`.

Consequently this branch is not a trivial fast-forward or a blind merge of two
heads. It starts at `origin/main@4607e3a`, reverses the functional deletion with
manual conflict synthesis, preserves main's newer shell/BSP/service behavior,
restores the dev business runtime and tests, and then applies the two reviewed
feature histories at exact merge boundaries.

The first-parent checkpoints are:

| Checkpoint | Commit | Meaning |
|---|---|---|
| Plan | `a461f3433938045698fdfba9651477c31575caee` | Integration design |
| Plan | `ec222616af6b49f982dd3d7aec4b09131e5ce2ff` | Executable plan |
| I1 | `3f1fa541dfabf28a958f25b766e77e1314dc5994` | Restore dev features on main framework |
| I1 hardening | `e686bbda5d9005ed90dd2f5379b5e68ee26c20ae` | Keep NVS init out of Wallpaper worker |
| I2a | `b015cc2ef0faaac13e2ad6c63d101144c3d0e41f` | Dual board profiles |
| I2a hardening | `ef9c9143cc82076e60c86f0dbb2b622b4ebfaf8c` | Profile-bound dependency graphs |
| I2b | `bcf86fdfd75253221b65ae06e139054e29f71d8f` | Central persistence init |
| I2b hardening | `137852945de185fd9eeb6b8acadaf477eb673998` / `cc5123f88f7d2b51479a5cc14722bd5b2e337647` | Fail-closed storage/Owner paths |
| I3a merge | `eb2c4ddbc116d34fe587365e92022267bdc379bb` | Animated Wallpaper merge |
| I3a hardening | `324d3af798f05857839b3f73d241b6778ad58bd0` / `5638f3df9caa793edf169eb5df100039b824e5ff` | Transfer lifecycle and Status identity |
| I3b | `a2881e297a2bfedc4d85f43bbb873c5058f7179b` | Runtime storage capacity |
| I3b hardening | `c14a19b85f2285f39ce3fb58172bc3b7dab5c495` / `837e0681a8aa62d90dd3d1366778b13278e1161c` | Storage/auth-loss failure semantics |
| I4 merge | `22ad435ee8cae52b99a273283203eeab7d467590` | Owner Rebind merge |
| I4 hardening | `00ad629febb1e18bfc9a8362fef3b741a7e54048` | Rebind recovery races |
| I5a | `f493232e53e3e0eb2a88e124aacaff7abea3b997` | Unified Home Wallpaper carousel |
| I5b | `19ec4d19937bb209844bb776c1ebeb84094c9211` | Home root and bottom-swipe Launcher |
| Task 9 fix | `75acc35d06d4dc631aadc2cb0867cc9978a86ecb` | Bind build/flash/monitor/debug to one selected board profile |

The animated merge `eb2c4dd` has exact parents `0f7fe98...` and fixed tip
`0f5b59b...`. The Rebind merge `22ad435` has exact parents `837e068...` and
fixed tip `0256c02...`. `00ad629` is the reviewed post-merge recovery hardening
that must stay with `22ad435`.

Fresh Task 9 verification exposed one production tooling defect after I5b:
`build.ps1` generated board-specific build roots/manifests, while the device
commands still consumed obsolete generic paths. Tests first reproduced both the
wrong-path behavior and an adversarial cross-wired manifest/build-root case.
Commit `75acc35` centralizes the profile map, makes build/flash/monitor/debug use
the selected manifest and build root, and requires the manifest validator to
bind that exact root before accepting any artifact. Both RED cases then passed;
the committed fix was independently reviewed with no Critical, Important or
Minor findings. It also updates the pre-existing byte manifest for the changed
tools README; no firmware feature behavior was changed by this fix.

## Integrated behavior

- V1 is the default 16 MiB/CST820 profile; S3 is the selectable 32 MiB/CST9217
  profile. Both use the same public BSP API and mutually exclusive touch-driver
  graphs.
- `app_main` is the sole `nvs_flash_init()` owner. `svc_settings`, `wp_repo`,
  `wp_auth`, and NimBLE storage are separate active domains; `app_state` is
  reserved but not opened by the current app path. No production path calls
  global `nvs_flash_erase()`.
- Wallpaper catalog order is shared by resident Home and the management app:
  four compiled built-ins plus uploaded static and animated entries, exposed as
  one typed previous/current/next window with stable selection.
- Home is the resident root. Top pull opens Settings Sheet, horizontal gesture
  changes Wallpaper, and bottom-up pushes Launcher. Launcher/app navigation
  preserves directional stack behavior and a single 12 px gesture owner.
- Home catalog mount is radio-independent. Only explicit Wallpaper management
  starts/stops BLE. Transfer characteristics `00..05` remain frozen; Storage
  Info is suffix `06`; request-driven Rebind is suffix `07`.
- Capacity is runtime-derived: 5 MiB maximum per object, 64 KiB reserve, eight
  uploaded manifest entries, protected-current minimal FIFO reclamation. V1
  exposes a 7 MiB store; S3 v2 exposes 23 MiB.
- Rebind permits one logical Owner and two physical bond slots. Exact-candidate
  journaling, 30,000 ms request deadline, session/transport/connection fences,
  terminal-first auth loss, and fail-closed persistence recovery are covered by
  host fault injection.

## Board and partition contract

| Profile | Generated config facts | Partition table | Migration note |
|---|---|---|---|
| `eebadge_v1` | V1 selected; 16 MiB Flash; CST820; NimBLE max bonds 2 | `nvs` 24 KiB, `phy_init` 4 KiB, factory app 8 MiB, SPIFFS 7 MiB | Default; normal updates preserve NVS/SPIFFS |
| `eebadge_s3` | S3 selected; 32 MiB Flash; CST9217; NimBLE max bonds 2 | v2: `nvs` 24 KiB, `phy_init` 4 KiB, factory app 8 MiB, SPIFFS 23 MiB | Old 4 MiB app / 27 MiB storage offsets are incompatible; full-device reflash plus explicit data migration required |

`partitions_32mb.csv` remains only for old-layout recovery. Do not replace or
flash only the app binary when migrating an old S3 device. Back up required
wallpapers, then explicitly erase the complete flash with the project-pinned
esptool. From `esp32/`, load it into the same clean PowerShell that will erase:

```powershell
. .\tools\common.ps1
$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot -Lock $lock -Layout $layout
$python = (Get-Command python.exe -ErrorAction Stop).Source

# Choose exactly one migration erase:
& $python -m esptool --chip esp32s3 --port <PORT> erase_flash
& $python -m esptool --chip esp32s3 --port <PORT> erase_region 0x810000 0x1700000
```

The second command erases exactly `[0x810000, 0x1f10000)`. Rebuild the S3
profile, run `tools/flash.ps1 -Board eebadge_s3 -Port <PORT>`, then restore or
re-upload data. This is an explicit one-time migration exception:
ordinary `flash.ps1` writes three images and intentionally never erases storage.
Without the explicit erase, old SPIFFS bytes remain inside the new storage
interval and the fail-closed mount will not format that non-erased data.
Whole-chip erase also deletes NVS Owner/bonds/settings/authentication state, so
the device must be reconfigured and paired through the Owner flow afterward;
the exact storage erase preserves NVS.

## Fresh automated evidence

All evidence below was rerun from the Task 9 candidate; no Task 1-8 pass claim
was reused. Windows PowerShell was used because `pwsh` is not installed.

### Test suite

The existing host cache was moved out of the active cache path before running:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass `
  -File esp32/tests/run-tests.ps1 -Suite all
```

Result: `EEBADGE_TESTS_OK suite=all count=32 failures=0` (exit 0). This includes
18 architecture, 4 BSP, 2 host, 4 porting and 4 workflow scripts. No test script
was skipped; the host script configured and built every C target from an empty
host build directory.
Notable dynamic evidence included:

- `wallpaper_alloc=132`, `wallpaper_free=132`, global uploaded-surface peak 3;
- repository 57 cases, including 29 interruption/recovery cases;
- storage adapter 22 cases with tri-state NVS and operation-local failure paths;
- Rebind service 37 cases, journal 19 cases / 34 corruption vectors;
- independent Status `03`, Storage Info `06`, and Rebind `07` handles/CCCDs;
- navigation at a non-production fake display size of 360×400 with one 12 px
  gesture owner.

### Pinned clean builds

Both old generated build directories were moved to a validated system-temp
backup path. The following were then run serially with `PYTHONUTF8=1`,
`PYTHONIOENCODING=utf-8` and the project-pinned ESP-IDF environment:

```powershell
cd esp32
powershell.exe -NoProfile -ExecutionPolicy Bypass `
  -File tools/build.ps1 -Board eebadge_v1 -Clean
powershell.exe -NoProfile -ExecutionPolicy Bypass `
  -File tools/build.ps1 -Board eebadge_s3 -Clean
. tools/common.ps1
$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot `
  -Lock $lock -Layout $layout
$python = (Get-Command python.exe -ErrorAction Stop).Source
$env:PYTHONIOENCODING = 'utf-8'
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$OutputEncoding = [Text.UTF8Encoding]::new($false)
& $python (Join-Path $layout.IdfPath 'tools/idf.py') -B build-v1 size
& $python (Join-Path $layout.IdfPath 'tools/idf.py') -B build-s3 size
```

| Profile | Build | `eebadge.bin` | SHA-256 | App partition | Headroom | Storage |
|---|---|---:|---|---:|---:|---:|
| V1 | PASS | 4,264,960 (`0x411400`) | `2bf0fef0ee454c88df2de962355b310746c228b0e362404d84717ce36fbc0a44` | 8 MiB (`0x800000`) | 4,123,648 (`0x3eec00`, 49%) | 7 MiB |
| S3 | PASS | 4,265,744 (`0x411710`) | `194c82676de0823a82d1df2765113711f819370b3ec09d32a5d1fabfa6d686f0` | 8 MiB (`0x800000`) | 4,122,864 (`0x3ee8f0`, 49%) | 23 MiB |

Both manifests identify candidate commit `75acc35d06d4dc631aadc2cb0867cc9978a86ecb`
and the same source digest
`8bffb157cb1b568e4edc27abc9abd7555a85a0934bbe39e2c753b46b9cf55be3`.
Each contains seven size/SHA-bound artifacts and its internal `buildRoot`
exactly matches the selected V1 or S3 profile.
The profile-generated sdkconfigs and decoded binary partition tables match the
board/Flash/touch/layout facts in the preceding table.

### Repository integrity

The following fresh checks passed:

```text
git diff --check origin/main...HEAD     PASS
git fsck --no-dangling                  PASS
unmerged paths                          0
conflict markers in esp32/docs          0
production nvs_flash_erase() calls      0
```

## Host fault injection versus physical validation

Host and architecture coverage proves deterministic code behavior under fake
backend failures; it does **not** prove electrical, RF, panel, touch-controller,
Flash endurance, timing or actual power-loss behavior. In particular, host
tests inject short writes, read/probe/commit/discard failures, interrupted
repository commits, corrupted manifests/packages/journals, queue pressure,
disconnect/timeout/auth-loss orderings, Owner mismatch and rebind recovery.
Those are automated PASS results only. Every hardware row below is still
`NOT RUN` because no physical board was flashed or operated in Task 9.

## Required physical matrix

| Board | Physical check | Status |
|---|---|---|
| V1 | Boot log, reset reason and BSP self-test | **NOT RUN** |
| V1 | CST820 touch coordinates, orientation and 12 px gesture lock | **NOT RUN** |
| V1 | CO5300 display, circular clipping, transitions and animation stability | **NOT RUN** |
| V1 | Top Settings Sheet drag/open/control capture | **NOT RUN** |
| V1 | Horizontal unified static/animated carousel | **NOT RUN** |
| V1 | Bottom-up Launcher and app return stack | **NOT RUN** |
| V1 | BLE static upload and reboot persistence | **NOT RUN** |
| V1 | BLE animation upload, playback, stop and reboot persistence | **NOT RUN** |
| V1 | Request-driven Rebind, passkey confirmation and reboot recovery | **NOT RUN** |
| S3 | Full v2 partition flash, boot log, reset reason and BSP self-test | **NOT RUN** |
| S3 | CST9217 IRQ touch coordinates, orientation and 12 px gesture lock | **NOT RUN** |
| S3 | CO5300 display, circular clipping, transitions and animation stability | **NOT RUN** |
| S3 | Top Settings Sheet drag/open/control capture | **NOT RUN** |
| S3 | Horizontal unified static/animated carousel | **NOT RUN** |
| S3 | Bottom-up Launcher and app return stack | **NOT RUN** |
| S3 | BLE static upload and reboot persistence | **NOT RUN** |
| S3 | BLE animation upload, playback, stop and reboot persistence | **NOT RUN** |
| S3 | Request-driven Rebind, passkey confirmation and reboot recovery | **NOT RUN** |

| Both boards: physical fault scenario | Status |
|---|---|
| Cut power during upload; reboot and inspect staging/catalog | **NOT RUN** |
| Fill SPIFFS; verify dynamic capacity, protected-current FIFO and 64 KiB reserve | **NOT RUN** |
| Upload corrupt/truncated/non-canonical animation package | **NOT RUN** |
| Connect encrypted non-Owner / residual bond; verify media authorization fails | **NOT RUN** |
| Interrupt distinct-identity and same-identity Rebind at each durable phase | **NOT RUN** |
| Make NVS/SPIFFS unavailable; verify fail-closed behavior and no global erase | **NOT RUN** |

## Recommended next action

Keep the branch and worktree intact. Because manifests bind both `HEAD` and the
source digest (which includes `esp32/README.md`), serially rebuild V1 and S3 on
the final documentation commit before any device command; otherwise the device
tools will correctly reject the historical Task 9 manifests. Then execute the
matrix above on one V1 and one S3, and append actual serial logs/device
identifiers before choosing a local merge or pull request. Do not mark a row
PASS from host evidence alone. For an old-layout S3, perform the backup,
explicit erase, full v2 reflash and restore before any app-only flash attempt.

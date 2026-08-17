# main / landin-dev hybrid integration handoff

## Handoff state

This document records the automated integration evidence collected on
2026-08-12. The final candidate is the symbolic `HEAD` of the isolated branch;
the document deliberately does not claim its own as-yet-unknown commit hash.

| Item | Value |
|---|---|
| Worktree | `C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev` |
| Branch | `codex/integrate-main-dev-hybrid` |
| Final candidate | `HEAD` |
| Pre-documentation production tip | `7ab09d13ae2d5453f0d02a62cea9e90ae9f472e8` |
| Test-infrastructure fix after that tip | `14ca98b100582623472ade5d9fd63dafb75ba062` |
| `origin/main` integrated | `0e1d59259baba7eb5a5e699e00e611bb3c8b73c5` |
| `origin/landin-dev` source | `42b58821b3ab2f9824b03448c97286295c3a1f6a` |
| Animated fixed tip | `0f5b59bfd6de6051604ea00d82417166ebcd0aed` |
| Rebind fixed tip | `0256c02b292109ae31419ad97f32296f7e45a74a` |
| ESP-IDF | `v5.5.4`, commit `735507283d5b2f9fb363a1901172dbd9e847945d` |
| LVGL | `9.5.0` |

No push, pull request, merge into `landin-dev`, branch deletion, physical flash,
or worktree cleanup was performed. Both final manifests must be regenerated
after this documentation commit and must identify the resulting `HEAD` and its
source digest before any device command is allowed.

## Why this is a semantic reconstruction

`main` reverted the typed dev runtime in
`9154b535dccc44b19bcb6fce51d3ab267e3c86c2`, then evolved its V1 BSP,
LVGL Wallpaper/Sheet and services. The hybrid branch therefore preserved main's
newer shell and board work while semantically restoring the dev runtime,
applications, storage and tests. It subsequently integrated the reviewed
animated Wallpaper and Owner Rebind histories, added dual-board support,
centralized persistence initialization, unified Wallpaper/catalog/navigation, and
bound device tools to board-specific artifacts.

While final verification was being prepared, remote main advanced again. The
new Kingham commit `0e1d59259baba7eb5a5e699e00e611bb3c8b73c5`
(`更新UI+BSP`) modified BSP display setup, Sheet and Wallpaper files. That increment
was merged semantically rather than copied wholesale:

| Checkpoint | Commit | Meaning |
|---|---|---|
| Prior handoff | `c99ae646676986a2d7b6c285319ce8cbb230cc5b` | Complete hybrid before latest-main increment |
| Latest-main merge | `d896dac58f8e16cde2d2966aa806942e4b0973b1` | Merge `0e1d592` UI/BSP intent |
| Sheet review fix | `7ab09d13ae2d5453f0d02a62cea9e90ae9f472e8` | Keep Wallpaper obscured until Sheet settle completes |
| Test harness fix | `14ca98b100582623472ade5d9fd63dafb75ba062` | Keep successful diagnostics on stdout |

Merge `d896dac` has exact ordered parents
`c99ae646676986a2d7b6c285319ce8cbb230cc5b` and
`0e1d59259baba7eb5a5e699e00e611bb3c8b73c5`. The two zero-byte upstream junk
paths containing U+F03A were inspected and intentionally excluded from the
merge result. The code block uses the literal ASCII escape spelling
`\\uF03A` rather than embedding a private-use character in this document:

```text
esp32/C\uF03AUserskingham.claudeclaude-notify-signalspermission
esp32/C\uF03AUserskingham.claudeclaude-notify-signalsstop
```

The earlier merge checkpoints and hardening commits remain ancestors of this
chain; their detailed rationale is preserved in the version history of this
handoff and in `.superpowers/sdd/progress.md`.

## Final integrated behavior

- V1 is the default 16 MiB/CST820 profile; S3 is the selectable 32 MiB/CST9217
  profile. Both expose one BSP API and profile-scoped touch dependencies.
- `app_main` is the sole `nvs_flash_init()` owner. `svc_settings`, `wp_repo`,
  `wp_auth` and NimBLE storage are separate domains. Production never performs
  a global `nvs_flash_erase()` recovery.
- Launcher is the only resident root. The single Wallpaper app visit owns the
  built-in/uploaded static/animated carousel and explicit BLE radio lifecycle.
  Rebind uses the global request-driven modal and its reviewed session,
  transport, journal and recovery fences.
- Capacity is runtime-derived: one object is at most 5 MiB, the repository
  reserves 64 KiB, protects the selected item, and uses minimal FIFO recovery.
  V1 exposes 7 MiB storage and S3 v2 exposes 23 MiB.

## Latest main conflict decisions

| Area | Upstream intent accepted | Hybrid contract retained |
|---|---|---|
| V1 BSP | LCD QSPI pixel clock raised to 80 MHz and logged | Dual-board profile selection, bounded display pipeline and diagnostics |
| S3 BSP | Common profile frequency hook | LCD QSPI remains 40 MHz until S3 signal-integrity validation |
| Display pipeline | Profile-driven `pclk_hz` | Two full-screen PSRAM buffers, queue depth 2, 8-row bounded transfers, 64 KiB internal reserve, physical mask and native LVGL images |
| Tear/DMA | None without physical and pinned-IDF proof | `ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE`; TE sync and direct PSRAM DMA remain off; no production `psram_dma_direct` field |
| Settings Sheet | Offset-based motion and 250 ms settle | One global top-layer sensor; close restores every covered page in place |
| Wallpaper | One page-scoped runtime visit | Native `lv_image` surface, non-top delete and global Rebind modal |

The active topology is:

```text
startup -> launcher (only resident root)
launcher -> wallpaper / weather / pomodoro / codex_usage
app back -> launcher at the same selected item
top-edge down on any page -> one global Settings Sheet overlay
non-top down on wallpaper -> delete menu
```

Each Wallpaper entry creates one native View/Runtime visit, posts a fresh
catalog request, and warms at most one of three slots per paced tick. Leave
hides images, clears sources, and destroys cache, player, timers, frame tokens,
and the visit. `wallpaper_surface` is a private native image/lifetime helper,
not a page or second presentation. The current corrective design is
[`2026-08-15-launcher-root-single-wallpaper-design.md`](../superpowers/specs/2026-08-15-launcher-root-single-wallpaper-design.md);
the older Wallpaper-root design remains frozen historical material.

The `flash_freq=80m` value in generated flasher metadata controls the external
Flash bus. It is not the CO5300 LCD QSPI pixel clock and does not justify raising
S3's LCD clock.

### Passive single-arena Sheet contract

The Sheet viewport stays fixed at `y == 0`. Open and closed are scroll offsets
`0` and the runtime Sheet height. Its content begins at offset `0`; an
equal-height spacer begins at `height`. The Sheet itself has its scrollable flag
removed and never becomes a native indev gesture recognizer. The global
top-layer 12-pixel sensor calls the manual Sheet drag API on every page.

Press begin and every drag update publish `DRAGGING`, including updates clamped
at an endpoint. A release from an intermediate offset begins a 250 ms animation;
an endpoint release may settle immediately. Wallpaper remains obscured until
release and, when animation is needed, throughout the settle. `SETTLED_OPEN` or
`SETTLED_CLOSED` is published only after release: immediately at an endpoint or
on animation completion. This closes the review finding where a drag that merely
touched the closed endpoint could expose Wallpaper before release.

## Board and partition contract

| Profile | LCD QSPI | Generated config facts | Partition table | Migration note |
|---|---:|---|---|---|
| `eebadge_v1` | 80 MHz | V1; 16 MiB Flash; CST820; max bonds 2 | `nvs` 24 KiB, `phy_init` 4 KiB, app 8 MiB, SPIFFS 7 MiB | Default; normal updates preserve NVS/SPIFFS |
| `eebadge_s3` | 40 MHz pending SI | S3; 32 MiB Flash; CST9217; max bonds 2 | v2: `nvs` 24 KiB, `phy_init` 4 KiB, app 8 MiB, SPIFFS 23 MiB | Old 4 MiB app / 27 MiB storage offsets require explicit migration |

`partitions_32mb.csv` is legacy recovery only. To move an old S3 device to v2,
back up required data and explicitly erase either the complete device or the
exact new storage interval before a full v2 flash:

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

The second command erases exactly `[0x810000, 0x1f10000)`. Ordinary
`flash.ps1` intentionally never erases storage. A whole-chip erase also removes
NVS Owner, bond, settings and authentication state; the exact storage erase
preserves NVS.

## Fresh pre-documentation evidence

These results describe immutable production code tip `7ab09d1`, before this
README/documentation edit. They are historical implementation evidence, not
permission to flash final `HEAD` artifacts.

### Test infrastructure RED/GREEN

The first empty-cache `-Suite all` run reported 30 of 32 scripts passing. Both
reported failures were successful host diagnostics emitted on stderr: Python
`unittest` wrote a successful EEPA run to stderr, and the repository cold-open
metric used `fprintf(stderr, ...)`. The suite treats any native stderr record as
a failing script, so this was test-infrastructure behavior, not two production
assertion failures.

TDD commit `14ca98b` adds a regression guard and routes successful diagnostics
to stdout. A second empty-cache run passed:

```text
EEBADGE_TESTS_OK suite=all count=32 failures=0
```

That aggregate contains 18 architecture, 4 BSP, 2 host, 4 porting and 4
workflow scripts. The final documentation commit still requires a fresh
post-commit rerun; this section intentionally does not predict its result.

### Pinned clean builds at code tip `7ab09d1`

The two profiles were cleaned and built serially under the pinned ESP-IDF with
UTF-8 environment variables. The generated manifests both identify
`7ab09d13ae2d5453f0d02a62cea9e90ae9f472e8`, use source digest
`00886cb8103b928943f545ba62efb6d0e7b496895c6b5d096ce86588f92b9221`,
bind their exact profile build roots, and contain seven size/SHA-bound
artifacts each.

| Profile | Build | `eebadge.bin` | SHA-256 | App partition | Headroom | Storage |
|---|---|---:|---|---:|---:|---:|
| V1 | PASS | 4,265,264 (`0x411530`) | `0628aac82bfcf2cfbfd32905f4d99d5048ae6d86d9ca1772dfa8c1ada13e0951` | 8 MiB (`0x800000`) | 4,123,344 (`0x3eead0`) | 7 MiB |
| S3 | PASS | 4,266,048 (`0x411840`) | `261fe132bc967bda2cec5ad3b87ed0ff8832636ddd01596a5f5525614b523910` | 8 MiB (`0x800000`) | 4,122,560 (`0x3ee7c0`) | 23 MiB |

Because this documentation commit changes `esp32/README.md`, it changes the
source digest even though it does not change firmware C sources. The manifests
above must therefore be rejected for final `HEAD`. Final verification must
rebuild V1 then S3 and require both new manifests to bind the final commit,
source digest, selected build root and seven artifacts. This source-digest
change is unrelated to the pre-existing static Wallpaper asset hashes.

## Host fault injection versus physical validation

Host and architecture tests prove deterministic code behavior under fake
backend failures. They do not prove electrical, RF, display timing, touch,
Flash endurance, actual power loss, or S3 operation at a different LCD clock.
No physical board was flashed or operated, so all 24 rows remain `NOT RUN`.

## Required physical matrix

| Board | Physical check | Status |
|---|---|---|
| V1 | Boot log, reset reason and BSP self-test | **NOT RUN** |
| V1 | CST820 touch coordinates, orientation and 12 px gesture lock | **NOT RUN** |
| V1 | CO5300 at LCD QSPI 80 MHz: SI, mask, transitions, flush/TE diagnostics | **NOT RUN** |
| V1 | Top Sheet drag, endpoint, 250 ms settle and control capture | **NOT RUN** |
| V1 | Horizontal unified static/animated carousel | **NOT RUN** |
| V1 | Launcher boot, single Wallpaper entry and same-item app return | **NOT RUN** |
| V1 | BLE static upload and reboot persistence | **NOT RUN** |
| V1 | BLE animation upload, playback, stop and reboot persistence | **NOT RUN** |
| V1 | Request-driven Rebind, passkey and reboot recovery | **NOT RUN** |
| S3 | Full v2 partition flash, boot log, reset reason and BSP self-test | **NOT RUN** |
| S3 | CST9217 IRQ touch coordinates, orientation and 12 px gesture lock | **NOT RUN** |
| S3 | CO5300 at LCD QSPI 40 MHz: SI, mask, transitions, flush/TE diagnostics | **NOT RUN** |
| S3 | Top Sheet drag, endpoint, 250 ms settle and control capture | **NOT RUN** |
| S3 | Horizontal unified static/animated carousel | **NOT RUN** |
| S3 | Launcher boot, single Wallpaper entry and same-item app return | **NOT RUN** |
| S3 | BLE static upload and reboot persistence | **NOT RUN** |
| S3 | BLE animation upload, playback, stop and reboot persistence | **NOT RUN** |
| S3 | Request-driven Rebind, passkey and reboot recovery | **NOT RUN** |

| Both boards: physical fault scenario | Status |
|---|---|
| Cut power during upload; reboot and inspect staging/catalog | **NOT RUN** |
| Fill SPIFFS; verify dynamic capacity, protected-current FIFO and 64 KiB reserve | **NOT RUN** |
| Upload corrupt/truncated/non-canonical animation package | **NOT RUN** |
| Connect encrypted non-Owner/residual bond; verify media authorization fails | **NOT RUN** |
| Interrupt distinct-identity and same-identity Rebind at every durable phase | **NOT RUN** |
| Make NVS/SPIFFS unavailable; verify fail-closed behavior and no global erase | **NOT RUN** |

## Required final automation

Before merge, push or any device command, run from final documentation `HEAD`:

1. Verify remote `main` still resolves to the integrated commit, and that both
   `origin/main` and the intended dev feature tips are ancestors of `HEAD`.
2. Move the host cache aside and rerun `tests/run-tests.ps1 -Suite all`; require
   `count=32 failures=0`.
3. Clean-build V1 then S3 serially under pinned ESP-IDF 5.5.4 and UTF-8.
4. Validate image size/headroom, generated sdkconfigs and decoded partition
   tables; require seven artifacts per manifest and `gitCommit == HEAD`.
5. Run `git diff --check`, `git fsck --no-dangling`, unmerged/conflict-marker,
   U+F03A path, and production NVS erase checks.
6. Keep every physical row `NOT RUN` until actual device logs identify one V1
   and one S3 and provide the corresponding observation.

Do not reuse the historical `7ab09d1` manifests after this docs commit. Keep
the isolated branch/worktree intact until the user chooses local merge, push/
pull request, branch retention or discard.

## Wallpaper navigation final contract

The navigation correction is docs/superpowers/specs/2026-08-16-wallpaper-single-owner-navigation-design.md. Launcher remains home, top-edge down opens global Settings, other downward gestures retain delete behavior, and Wallpaper uses native lv_image sources.

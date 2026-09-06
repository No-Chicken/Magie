# Retired Launcher audits

The independent Launcher UI was removed on 2026-09-06. These four mixed audits
retain historical UI/BSP/domain assertions for reference; they require deleted
UI files and cannot certify the current firmware. Each file stops immediately
with `RETIRED_LAUNCHER_AUDIT` when invoked. Their `.historical.ps1` suffix keeps
them outside `run-tests.ps1` discovery.

- `architecture-component-layering.historical.ps1`
- `architecture-project-structure.historical.ps1`
- `architecture-wallpaper-value-contract.historical.ps1`
- `bsp-display-performance.historical.ps1`

The pure Launcher UI tests and their 11 host targets were removed. The BSP image
checks previously embedded in `app_interaction_bindings_test.c` remain in
`../host/wallpaper_bsp_image_test.c`. Domain, bridge, protocol, storage and animation
player tests remain separate. Current product verification is
`tests/run-tests.ps1 -Suite all` and `tools/ui_tests`.

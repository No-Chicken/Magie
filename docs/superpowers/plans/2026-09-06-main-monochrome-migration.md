# Main monochrome migration implementation plan

Goal: keep only the approved monochrome apps under main's MenuHost/View/svc architecture.
Architecture: Views own LVGL widgets and animations; existing svc APIs own business state.
No legacy subapps registry, app message bridge, weather bitmap decoder or duplicate Launcher.

- [x] Merge pinned main 658f8a2 without committing; accept removal of obsolete runtime components.
- [x] Adapt three monochrome Views to svc APIs and main i18n keys; remove colored assets and build dependencies.
- [x] Keep main fonts and shared controls, verified upward navigation, BLE DLE and EEGF parser fixes.
- [x] Adapt UI behavior tests to native service APIs; cover timing/editor, quota clipping and lifecycle/navigation.
- [x] Run host UI/service tests, EEGF conformance, and draft board builds; inspect generated previews. Draft board results are superseded below.
- [x] Record final strict-main diff and verification. Do not merge back to main, push or flash without further approval.

Final user clarification: strictly follow main 658f8a2. Adopt its native ESP-IDF project, BSP, dependency lock and partition configuration; remove legacy build wrappers/profiles and all extra public App/navigation interfaces. Earlier dual-profile build results apply only to the superseded draft. Revalidate the final main framework without flashing hardware.

- [x] Revalidate strict-main native build, unchanged public headers, and host UI/EEGF tests before the local merge commit. Native IDF 6.0.2 build passes after enabling main shutdown page's existing Montserrat 28 dependency; long Windows paths use local CMake response files. Signed image is 2,035,712 bytes, with 35% of main's 3 MiB slot free.

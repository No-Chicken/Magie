# Task 3 Implementation Report

## Status

COMPLETE

- Base: `0c44b7f1e29bb2e8efdb920c605a034a6ba1128d`
- Commit: the Task 3 commit containing this report; the immutable hash is reported in the handoff.
- Scope: Task 3 only. The four now-unreferenced root/test/fake files remain for physical deletion in Task 5.
- Hardware: not flashed or exercised.

## Implemented behavior

- Collapsed Wallpaper to one runtime attachment and transaction API:
  `wallpaper_runtime_attach(runtime, surface)`, `wallpaper_runtime_detach(runtime)`,
  `wallpaper_runtime_move(runtime, direction, neighbor)`, and
  `wallpaper_runtime_transition(runtime, item_id, committed)`.
- Removed the compiled Browse/Management presentation enum, runtime branches,
  compatibility names, slide callbacks, and surface slide ownership.
- Kept the native view as the sole position-animation owner and the runtime as
  the sole typed business-transaction owner.
- Attached the runtime to `wallpaper_view_surface()` immediately after the view
  shell is built. Teardown detaches first, destroys/clears the view's LVGL image
  sources, and only then deinitializes the runtime descriptor cache.
- Reduced the surface to exactly three LVGL images and frame-only callback
  ownership. Frame presentation explicitly invalidates its image; destroy
  retires the frame once, clears all image sources, then deletes the surface.
- Made the global-settings bridge controller-only, removed
  `wallpaper_app_state()`, and removed `wallpaper_root.c`, `wallpaper_root_test`,
  and `fake_wallpaper_surface.c` from compiled host/firmware topology.
- Preserved the three-slot cache, 500 ms transaction fence, typed ABI, paced
  materialization, stale-sequence handling, and one-shot frame retirement.
  Task 4 gesture behavior was not changed.

## TDD and compatibility evidence

RED was observed before production migration:

- `wallpaper_runtime_test_run` did not compile against the final two-argument
  attach/detach and three-argument move interfaces.
- `wallpaper_surface_test_run` did not compile because
  `wallpaper_surface_clear_sources()` and LVGL invalidation observability did
  not yet exist.

The mandated direct-rename checkpoint retained the old attach/detach bodies and
all three dual-presentation cases under `wallpaper_runtime_compat_*`. Both
`wallpaper_runtime_test_run` and `app_interaction_bindings_test_run` passed at
that checkpoint before the final callers and bodies were migrated and the
compatibility symbols were removed.

The brief's new successful single-visit example initialized
`fake_runtime_t fake = {0}` even though the test immediately requires a
successful typed move post. This made the checkpoint fail at the move assertion
for the fake's intended `post_result == false` behavior. With explicit parent
approval, only the new successful compat/final test was corrected to
`{.post_result = true}`. Failure-path tests retain false posting and separately
assert false/no-mutation behavior.

During GREEN, attach's required retry behavior exposed expected call-count
changes in retained failed-neighbor/fallback tests. The assertions were updated
to account for attach retrying failed entries and fallback selection being
attempted once before attachment and once after re-materialization; transaction,
timer, and failure fencing remained unchanged.

## Verification

The final combined focused command exited 0:

```text
wallpaper_runtime_test_run: PASS
wallpaper_surface_test_run: PASS
app_interaction_bindings_test_run: PASS
  EEBADGE_APP_INTERACTION_BINDINGS_OK apps=4 wallpaper_peak=3 wallpaper_alloc=142 wallpaper_free=142 gesture=12px/220ms
wallpaper_animation_player_test_run: PASS
  WALLPAPER_ANIMATION_PLAYER_TESTS_OK
home_navigation_test_run: PASS
  EEBADGE_HOME_NAVIGATION_OK root=launcher fallback=not-found-only transition=fenced single=stable vertical=consumed release=once geometry=runtime
```

All seven architecture gates exited 0:

```text
EEBADGE_COMPONENT_LAYERING_OK
EEBADGE_DISPLAY_PERFORMANCE_OK buffer_height=466 buffers=2 spi_rows=8 queue_depth=2 nimble=secure-peripheral animation=3slots wallpaper=3surfaces
EEBADGE_HOME_NAVIGATION_OK root=launcher stack=app transitions=4 arena=single threshold=12 metrics=runtime management=native
EEBADGE_LAUNCHER_WALLPAPER_OK root=launcher page=wallpaper runtime=typed-3-slot surface=lv_image settings=global+sole+mutation launcher=integration legacy=absent
EEBADGE_PROJECT_STRUCTURE_OK legacy_paths=0 animation_bsp=bounded
EEBADGE_SIMULATOR_PARITY_OK source=locked abi=wallpaper-v11-command-v7 semantic_entries=simulator+firmware icons=3 hold_arc=420 direct_exit=1
EEBADGE_WALLPAPER_VALUE_CONTRACT_OK abi=exact pointer_free=1 adversarial=6 spsc=atomic epochs=catalog/radio structure=typed-3-slot builtins=4 capacity=dynamic borrowed=1 timer-fenced=20ms values=locked
```

The V1 firmware build passed after enabling Python UTF-8 mode to avoid a Windows
GBK stdout encoding failure in `idf.py`:

```text
EEBADGE_BUILD_OK board=eebadge_v1 app=build-v1/eebadge.bin size=4264032 sha256=48e892bc34e999cc53ea0daa2e6d9e3ff9820f23b4c5fe5d06c51158279f171e
```

The final static boundary audit passed with no compiled root dependency, no
retired presentation/compat/slide token, no NULL-surface attach call, and exactly
13 `build_and_attach_runtime_surface()` references (the helper plus 12 migrated
tests).

## Self-review

- The bridge and both CMake graphs contain no `wallpaper_root` target/source or
  fake-surface dependency.
- The runtime attachment rejects null/unbuilt/pre-borrowed surfaces, installs
  only frame-retirement ownership, and restores the original callback on detach.
- Detach retires any frame before clearing callbacks and cancels its visit-owned
  fallback timer; runtime deinit still owns descriptor release.
- Surface teardown clears current/incoming/frame LVGL sources before the runtime
  cache can release their descriptors.
- Frame draw/delete/timeout/detach/destroy paths retain exactly-once retirement
  coverage, including timer-creation failure.
- Runtime tests retain the 499/500 ms fence, typed move/select/cancel ordering,
  paced materialization, stale sequences, failed neighbors, cover restoration,
  and timer-failure cases.
- `git diff --check` passed. The pre-existing
  `.superpowers/sdd/progress.md` modification was not touched, staged, restored,
  or committed.

## Concerns

- No Task 3 code or interface blocker remains.
- The first V1 invocation stopped in ESP-IDF's output converter with a host GBK
  `UnicodeEncodeError`; the identical build passed with `PYTHONUTF8=1`. This is
  an environment/output issue, not a firmware diagnostic.
- `wallpaper_root.c`, `wallpaper_root_test.c`, and the fake surface still contain
  legacy APIs because Task 5 owns their physical deletion. They are intentionally
  unreferenced and uncompiled after this task.

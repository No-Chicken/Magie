# Service session / frame bridge review regressions

These tests compile exact production service functions and the unchanged production frame bridge against deterministic boundary doubles. They cover session and frame contracts; they do **not** claim to reproduce FreeRTOS scheduling, BLE, Flash, or device display behavior.

From a C/C++ build environment with Python and CMake:

```text
cmake -S esp32/tests/tinyrt/service_review -B tmp/tinyrt-service-review-build
cmake --build tmp/tinyrt-service-review-build
ctest --test-dir tmp/tinyrt-service-review-build --output-on-failure -V
```

`extract.py` regenerates the selected production functions from `esp32/components/svc/svc_apps.c` during CMake configuration. CMake tracks that source so a change triggers regeneration. Missing functions fail configuration rather than silently using copied implementation.

Verified on Windows x64, MSVC 19.51, `/W4 /WX`, 2026-10-01:

- `SERVICE_SESSION_REVIEW 342 checks PASS`: installing / obsolete identity rejected before allocating a session; queue-full preserves previous session; successful launch publishes under service lock; stop or newer session during final metadata lookup blocks old frame publication; current asynchronous lookup failure is visible; old lookup/start/event failure does not overwrite newer state; completed events cannot publish after stop; stale stop cannot kill the current session. A launch updates the shared catalog after discovering a quarantined package, including when that launch fails or is superseded; a failed catalog lookup preserves the prior catalog and original launch failure. Mutex double rejects recursive acquisition and publication without the service lock. Manager calls assert the service lock is not held.
- `FRAME_BRIDGE_REVIEW 44 checks PASS`: complete input and output deep copies, owner isolation, sequence filtering, clear, null/zero arguments, balanced mutex ownership. This target links `esp32/components/app_bridge/app_frame.c` directly.

Prior to the service fix, a throwaway production extraction reproduced accepted-but-silent INSTALLING/NOT_FOUND launch outcomes and a RUNNING/first-frame publication after a stop injected during final metadata lookup. The durable tests assert the corrected behavior.

The catalog regression first failed against the unchanged production `start_owner`: a successful launch left two snapshot entries after the manager reported only one healthy package. The same extracted-function test passes after publishing the verified catalog under the service lock.

# EEBadge TinyRT product regressions

These suites compile EEBadge board/services/BLE code with host doubles, or run
product app TypeScript. They do not access devices. Configure `port`, `service`,
`service_review` and `transport` independently with CMake from the product root:

```text
cmake -S esp32/tests/tinyrt/<suite> -B build/tinyrt-<suite> -G Ninja -DPython3_EXECUTABLE=<python>
cmake --build build/tinyrt-<suite>
ctest --test-dir build/tinyrt-<suite> --output-on-failure
```

Use an x64 MSVC development environment on Windows. The `port` suite also requires
an explicit `-DIDF_PATH=<IDF 6.1 source>` for the production ROM CRC implementation.
Initialize the pinned submodules at `esp32/tinyrt` and `esp32/tinyrt-sdk` first.
Product CMake defaults resolve the core under `esp32/tinyrt`; explicit
`TINYRT_ROOT` overrides remain available where supported.
Use fresh build directories after relocation; historical build folders are not
reproducible inputs. `review` is a standalone signed bulk-memory rejection probe;
see its RESULTS.md for explicit core/WAMR and SDK authoring boundaries.
`package_esp32` is an ESP-IDF compile smoke project, not a host CTest suite.

Python protocol and Windows pairing tests belong to
`esp32/tinyrt-sdk/tests/transport`, and package CLI tests to
`esp32/tinyrt-sdk/tests/package`. The pairing test
loads SDK `tools/ble_install.py` directly so patches affect the actual globals.
Product tests have no dependency on the retired core authoring-tool copies.

From the product root, `node --test esp32/tests/tinyrt/review/ble_client/review.test.mjs`
runs the product TypeScript BLE review with a fake radio. App tests and build are
`npm --prefix app test` and `npm --prefix app run build`. The real LVGL host UI
suite is documented in `esp32/tools/ui_tests/README.md`.

`service` and `service_review` cover normal-stop error propagation and repeated
stop behavior, session/frame isolation, and frame allocation cleanup. The
allocator tests compile the ESP path with heap/RTOS doubles and require
`SPIRAM|8BIT`, without falling back to internal or DMA memory. Runtime instruction
budgets, optional guest stop, and failed-stop KV rollback run against real WAMR in
`esp32/tinyrt/tests/runtime` and `esp32/tinyrt/tests/integration`; product service
doubles do not substitute for those tests. The path/CLI delegation checks are
`python -m unittest discover -s esp32/tools/tests -p test_tinyrt_paths.py -v`.

`service_review` also exercises the production package-only receive service:
idle startup, explicit open/close, OTA ownership, bond-aware pairing, receive
progress/results, interruption and close failure retry. The simplified BLE
sender tests are `python -X utf8 -m unittest discover -s esp32/tools/tests -p
test_apps_push.py -v`. See [App Hall workflow](../../tools/docs/APPS_TESTING.md).

`ota` compiles the production OTA enable/status entry points with host radio
doubles. It checks the local 120-second first-pair window, existing bond reuse,
shared-radio ownership, idempotent opening, and pairing failure cleanup. The
legacy firmware/assets sender pairing checks are `python -X utf8 -m unittest
discover -s esp32/tools/tests -p test_ota_pairing.py -v`. Neither suite accesses
Bluetooth hardware or writes a device partition.

Historical machine-specific execution logs are archived outside the published
source tree. Reproduce tests from these sources; dated RESULTS.md summaries
retain their stated host/device evidence boundaries.

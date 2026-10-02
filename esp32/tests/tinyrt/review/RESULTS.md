# Runtime boundary review, 2026-10-01

Confirmed and fixed: WAMR classic instruction metering counted `memory.fill`, `memory.copy` and `memory.init` as one opcode irrespective of byte length. The shared profile enabled bulk memory. A legitimate signed 436-byte application could therefore request substantially more CPU work than a scalar loop with the same budget.

Historical host reproduction before the change used the real package verifier (BCrypt P-256/SHA256), authenticated policy, real WAMR loader and TinyRT runtime. Both fixtures declared 16 memory pages and only 100 instructions, not the maximum 100000:

| Payload per fill | Package validation | Completed fills | Host event time | Final state |
|---|---|---|---|---|
| 0 bytes | OK | 11 | 0.025 ms | instruction limit exceeded |
| 1048576 bytes | OK | 11 | 0.152 ms | instruction limit exceeded |

The byte count, not the short host timing ratio, proves the metering mismatch. These are Windows x64 timings and do not predict ESP32 timing. The test processed only 11 MiB; no board was connected or exercised.

The MVP now disables `WAMR_BUILD_BULK_MEMORY`. Six independent Wasm fixtures cover memory.fill/copy/init/data.drop and table.copy/fill. Before changing configuration, the first four expected rejections failed (`runtime checks=865 failures=4`); after the change all passed (`865 failures=0`). Reference types and GC were already disabled; WAMR guards table bulk instructions under those features. Existing counter v1/v2 and color applications still load and run. Real signed package/store/manager/WAMR integration passes all 144 checks. The existing MSVC AddressSanitizer build was regenerated with the same configuration and all 865 runtime checks passed without sanitizer diagnostics. The signed bulk fixture now fails `tinyrt_package_inspect` with VERIFY_FAILED and zero output metadata, before execution.

Disabling bulk exposed an upstream WAMR 2.4.5 empty C struct rejected by MSVC. The shared profile explicitly enables MODULE_INST_CONTEXT, which only exposes native C context APIs. It adds eight pointers per instance and eight static destructor pointers (32 + 32 bytes on ESP32, 64 + 64 bytes on Windows x64), does not register any guest imports or enable guest opcodes, and is bounded by the existing single-instance policy. No context keys are allocated by TinyRT. The pinned WAMR checkout remains unchanged and clean.

Reproduction artifacts: `make_bulk_fixture.py`, `test_bulk_meter.c`, `CMakeLists.txt`. Generate fixtures into an ignored build directory and sign using the separate SDK `tools/package.py` with the explicit PUBLIC TEST key, memory-pages=16, permissions=7, budget=100. The standalone review target includes core `cmake/HostWamr.cmake` and builds its pinned WAMR/runtime dependency. Configure `esp32/tests/tinyrt/review` with an explicit `-DWAMR_ROOT_DIR=<clean-pinned-WAMR-checkout>`; no previous binary library is required. Pass `--expect-rejected` as the final argument to verify the signed fixture is rejected without executing it. The historical execution path refuses budgets above 100.

Other reviewed boundaries: package validation precedes instantiation, start sections and implicit constructors are rejected, ABI imports/exports are type checked, native text pointers are bounds checked and copied, native storage operations remain RAM-only, allocation and single-instance lifecycle stay bounded, failed guest calls poison the instance. No additional concrete bypass was found in those paths. This review does not claim arbitrary hostile loader input has a hard wall-clock deadline; instruction quotas are not a complete real-time guarantee.

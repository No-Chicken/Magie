# Service wire tests

The build extracts the exact production `metadata_owner`, `runtime_owner` and management dispatch functions. Independent manager/security boundaries supply authenticated metadata; the production profile container and wire encoders are compiled directly. Tests cover schema 1 section details, selected AOT/Wasm fallback, rejected obsolete requests, identity and schema errors, BUSY/error propagation, disabled profile bytes, enabled profile fields, copied lifetime, mandatory backend/guard readiness and invalid profile rejection.

Run with a desktop C compiler and explicit Python interpreter:

```powershell
cmake -S esp32/tests/tinyrt/service_wire -B path/to/service-wire-build -DPython3_EXECUTABLE=path/to/python.exe
cmake --build path/to/service-wire-build
ctest --test-dir path/to/service-wire-build -V
```

This suite validates wire/state behavior, not BLE radio, FreeRTOS scheduling or native machine-code safety. The original service protocol suite remains at `../service`; GATT authentication policy and transfer management checks are in `../transport`.

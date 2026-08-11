# Animated Wallpaper offline tools

`eepa_conformance.py` is standard-library-only and independently validates the
frozen EEPA v1 package and v2 wire trace. It is not Flutter/product firmware.

```powershell
python .\tools\wallpaper-animation\eepa_conformance.py build-fixture --output .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin
python .\tools\wallpaper-animation\eepa_conformance.py inspect .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin
python .\tools\wallpaper-animation\eepa_conformance.py make-trace --package .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin --output .\tests\fixtures\wallpaper-animation\transfer-v2-golden.json --name Blink
python .\tools\wallpaper-animation\eepa_conformance.py verify-trace .\tests\fixtures\wallpaper-animation\transfer-v2-golden.json
```

`inspect` exits nonzero with deterministic `EEPA_INSPECT_ERROR:` diagnostics for
bad CRC, bounds, reserved bytes, alignment, directory/tile order, full PackBits
input/output consumption, edge tiles, limits, or trailing bytes. `make-trace`
uses transfer ID `0x01020304`, 192-byte DATA chunks and no wall clock. The JSON
schema includes canonical package bytes, SHA-256, name, transfer parameters and
ordered exact hex frames: Capabilities, QUERY, BEGIN, DATA*, resume QUERY,
COMMIT. `verify-trace` independently rebuilds all of them, including DATA CRCs.

`ble_upload.ps1 -DryRunTrace` runs only package/name preflight plus the same
trace generation; it never loads WinRT or touches Bluetooth. Its live mode is a
non-product Windows GATT diagnostic client and relies on Windows MITM pairing UI.

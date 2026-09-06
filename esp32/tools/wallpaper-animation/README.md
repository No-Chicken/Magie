# Animated Wallpaper offline tools

`eepa_conformance.py` is a standard-library-only builder and independent
validator for raw EEPA v2 packages and Wallpaper Transfer v2 traces. It accepts
only complete 466 x 466 RGB565_LE frames; there is no legacy package fallback.

```powershell
python .\tools\wallpaper-animation\eepa_conformance.py build-fixture --output .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin
python .\tools\wallpaper-animation\eepa_conformance.py inspect .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin
python .\tools\wallpaper-animation\eepa_conformance.py make-trace --package .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin --output .\tests\fixtures\wallpaper-animation\transfer-v2-golden.json --name Blink
python .\tools\wallpaper-animation\eepa_conformance.py verify-trace .\tests\fixtures\wallpaper-animation\transfer-v2-golden.json
```

`inspect` checks the 64-byte header, every 16-byte directory entry, canonical
offset/length formulas, reserved zeros, duration bounds, exact package length,
and every full-frame CRC. `make-trace` uses transfer ID `0x01020304`, 192-byte
DATA chunks and no wall clock. The stable JSON includes canonical package
bytes, SHA-256, name, transfer parameters and exact ordered Capabilities,
QUERY, BEGIN, DATA, resume QUERY and COMMIT bytes.

`ble_upload.ps1 -DryRunTrace` performs package/name preflight and creates the
same deterministic trace without loading WinRT or touching Bluetooth. Live mode
is a non-product Windows GATT diagnostic client and requires Windows MITM
pairing UI.

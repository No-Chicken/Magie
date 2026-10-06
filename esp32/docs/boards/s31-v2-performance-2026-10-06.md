# S31 V2 performance bench, 2026-10-06

Historical experiment only. At the user's request, the PPA implementation,
new bench commands and diagnostics were subsequently removed. Display/UI code
and software draw settings were restored to the last S3 baseline (`d9627aa`).
The measurements below do not describe the final minimal-port firmware.

## Verified menu comparison

Same board, CPU 320 MHz, PSRAM 100 MHz, flash DIO 40 MHz, XIP disabled,
32-row double draw buffers. The test console scrolls the existing menu every
500 ms. Each phase lasts 40 seconds; transition windows are excluded.
Raw captures: `tmp/s31-menu-ab.log` and `tmp/s31-menu-ab.jsonl` in the workspace.

| Mode | Completed display refreshes/s | Mean render time | Display errors |
|---|---:|---:|---:|
| Software, first pass | 34.6 | 23.0 ms | 0 |
| BSP PPA opaque fills | 28.6 | 29.6 ms | 0 |
| Software, repeat | 34.7 | 23.1 ms | 0 |

PPA performed about 1,500 fills per 10-second window, with zero fallbacks.
The driver canary test passed. The menu's many small strip operations cost
more in DMA setup and synchronization than they save in fill time. Refresh
rate decreased about 18%; the UI PPA production default is therefore off.
These are completed display transfers, not optical measurements of the panel.

## Assets and games

The 1,960,896-byte asset pack was written with magic-last commit and verified.
Device boot recognizes demopic1 and demopic2 at 466 x 466, plus anim converted
to 38 MJPEG frames at 466 x 466. Approximately 3.13 MiB remains in the 5 MiB
asset partition.

S31 RISC-V AOT packages were generated for Bird (655,628 bytes) and Wave
(165,560 bytes). Installation and game performance measurements remain pending:
USB disconnected during Bluetooth initialization/RF calibration, and COM11
disappeared. No successful installation or game speed improvement is claimed.

An XIP-from-PSRAM candidate compiled successfully but has not been flashed
or measured. Production defaults retain the verified non-XIP configuration.

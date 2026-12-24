<a id="top"></a>

<p align="right"><a href="README.md">中文</a> | <b>English</b></p>

<h1 align="center">Magie</h1>

<p align="center">An endlessly DIY-able electronic pendant.</p>

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL3.0-green" alt="GPL-3.0">
  <img src="https://img.shields.io/badge/MCU-ESP32S31-lightblue" alt="ESP32-S31">
  <img src="https://img.shields.io/badge/UI-LVGL_v9-red" alt="LVGL 9">
  <img src="https://img.shields.io/badge/OS-FreeRTOS-green" alt="FreeRTOS">
  <a href="https://github.com/No-Chicken/Magie/stargazers"><img src="https://img.shields.io/github/stars/No-Chicken/Magie.svg" alt="GitHub Stars"></a>
</p>

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/702b89f3b88e40d7991adf2eee0f62c4.png?x-image-process=image/resize,w_1800/rounded-corners,r_6p/format,webp" alt="Magie pendant" width="100%">
</p>

<p align="center">
  <a href="#play">Highlights</a> ·
  <a href="#usage">Usage</a> ·
  <a href="#apps">App development</a> ·
  <a href="#code">Code structure</a> ·
  <a href="#ecosystem">App and community</a> ·
  <a href="#hardware">Hardware</a> ·
  <a href="#license">License</a>
</p>

**Magie** is a round-screen electronic pendant. Show your favorite pictures and GIFs, install apps and play mini games on it. You can develop your own apps or games and share them as `.trpkg` packages that others install with one tap. You can also design your own accessories, such as a gamepad or a desk dock, and attach Magie to them magnetically.

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/88349d020f4247e8aed412e6bd4775b3.jpg?x-image-process=image/resize,w_900/rounded-corners,r_4p/format,webp" alt="Magie hanging on a backpack" width="32%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/83b48be4113b4fb69d6d9d8a115221a3.jpg?x-image-process=image/resize,w_900/rounded-corners,r_4p/format,webp" alt="Magie in hand" width="32%">
</p>

<a id="play"></a>

## Highlights

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/2772030cd0d3466baa439fbfa72f2e9b.gif" alt="Magie gestures and app hall" width="400">
</p>

<p align="center">
  <a href="https://image.lceda.cn/oshwhub/pullImage/ff58ffaf229449a5a4b010219bf2d719.gif">Change pictures from the phone</a> ·
  <a href="https://image.lceda.cn/oshwhub/pullImage/7c7a2bc69c184d9fb7ff0adaa650bbac.gif">Install and open a mini game</a> ·
  <a href="https://image.lceda.cn/oshwhub/pullImage/995173947ef0420aa991e63fb00d48b1.gif">Community demo</a>
</p>

<a id="usage"></a>

## Usage
### On-device controls

**Touch:** On the home screen, swipe up for the menu (settings, firmware update, picture transfer, app hall). Swipe down for the quick panel (battery, brightness, volume, Bluetooth pairing, power off). While showing pictures, swipe left or right to switch, and long-press to toggle between pictures and GIFs.

**Keys:** The lower key on the right is the power key. Long-press it to turn on or off. The upper key is the user key. By default a short press of it goes back or cancels. Double-press it on a picture or GIF page to delete items, and long-press it on the home screen to lock touch (long-press again to unlock). You can change the home long-press and the user key double-press and long-press actions in "Settings → Interaction".

While an app is running, swipe in from the left or right edge of the screen to return to the app hall. Apps that support custom edge swipes can use this gesture to open their own menu. Long-press the user key to quit an app.

> [!TIP]
> The full gesture, key and menu guide is in [docs/user-guide.md](esp32/docs/user-guide.md) (Chinese).

### Flashing and OTA

A new chip has no program. Hold the Boot key while plugging in USB, then flash the full `.bin` with the [ESP Flash Download Tool](https://www.espressif.com/en/support/download/other-tools). After that, open "Firmware update" to upgrade over Bluetooth from a paired phone or PC, or over USB from a PC.

<details>
<summary><b>Flashing and OTA screenshots</b></summary>
<br>
<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/11ffbaccbafa4f64aa7d649e06ddb8d7.png?x-image-process=image/resize,w_960/rounded-corners,r_4p/format,webp" alt="ESP Flash Download Tool" width="46%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/1c34d84ed1384b6683a48e32a46bbf29.png?x-image-process=image/resize,w_960/rounded-corners,r_4p/format,webp" alt="OTA update from the Magie app" width="46%">
</p>
</details>

<details>
<summary><b>Common developer commands (run in <code>esp32/</code>)</b></summary>
<br>

| Task | Command |
|---|---|
| Full flash (test board, serial) | `python tools/cli/flash_all.py --port COM11 [--skip-build] [--assets build/assets.bin]` |
| Firmware OTA | `python tools/cli/ota.py --transport ble`; `python tools/cli/ota.py --transport usb --port COM11` |
| Assets (pictures / GIFs) | `python tools/cli/assets.py push photo.png --name sunset` |
| Apps (pack / install / manage) | `python tools/cli/app.py app.trpkg`, `python tools/cli/app.py build <app dir> --install` |

Full usage is in [tools/README.md](esp32/tools/README.md).

</details>

<a id="apps"></a>

## App development and publishing

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/readme/fx/pipeline-dark.svg">
    <img src="docs/readme/fx/pipeline-light.svg" alt="Get the SDK, build and preview on PC, pack .trpkg, test on device over USB, build the release ZIP, upload for community review" width="100%">
  </picture>
</p>

### Get the SDK

The [Magie firmware repo](https://github.com/No-Chicken/Magie) has two submodules: [TinyRT](https://github.com/No-Chicken/tinyrt) runs the apps, and the [TinyRT SDK](https://github.com/No-Chicken/tinyrt-sdk) provides templates, examples and packing tools. If you only want to build apps or mini games, start from the SDK examples. You can also hand the SDK docs and examples to an AI assistant.

```bash
git clone --recursive https://github.com/No-Chicken/Magie.git
```

### Develop and test on the device

Build and preview on your PC with the SDK, then run `pack` to produce a **.trpkg** for the ESP32-S31. Make sure the app's ABI and minimum firmware match the device. To test on the device, connect it over USB, open "App hall → + Add" on the pendant, run `python tools/tinyrt.py install path/to/app.trpkg` from the SDK root, and launch the app from the hall once installation completes.

```bash
python tools/tinyrt.py install path/to/app.trpkg
```

<a id="release"></a>

### Pack and publish

After testing on the device, prepare a cover, screenshots, a description, release notes and license notes. Run the SDK `release` command to build the **release ZIP**, then upload it to the community for review. When updating a published app, remember to bump `version` in `app.json`. See the release bundle spec in the SDK repo for details.

<a id="code"></a>

## Code structure

### Software architecture

The firmware is layered into UI, system services and board support. Sampling tasks pass data through app_bridge, and standalone apps run as AOT on TinyRT / WAMR. [Firmware architecture and build guide](esp32/README.md) · [Submodules and WAMR](docs/README.md#准备固件源码)

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/228118a3bd1f402f9396f1f44505f6ef.png?x-image-process=image/resize,w_1600/rounded-corners,r_2p/format,webp" alt="Magie software architecture" width="90%">
</p>

<details>
<summary><b>Flash partitions</b></summary>
<br>

The 16 MiB flash uses two OTA firmware slots and stores pictures/GIFs, app packages and app data separately. Installing a mini game never requires reflashing the main firmware. To use 32 MiB flash, update the chip configuration, partition table and [BSP flash layout checks](esp32/README.md#flash-分区) together.

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/6450843387d24bb9a91bb62cb9d7bc48.png?x-image-process=image/resize,w_1600/rounded-corners,r_2p/format,webp" alt="Magie 16 MiB flash partitions" width="90%">
</p>
</details>

<details>
<summary><b>Accessory input over PogoPin, USB and BLE</b></summary>
<br>

The 4-pin PogoPin on the back connects gamepads, text input accessories and DIY docks over UART. A PC can also send gamepad input and text to a foreground app over USB-C without Bluetooth pairing. All three connections use `acc_proto`. [USB input tool](esp32/tools/dev/usb_input.py) · [Accessory protocol](esp32/components/acc_proto/PROTOCOL.md)

Since firmware 0.4.17, a foreground app with the `REMOTE_INPUT` permission can open a BLE input window so a bonded client fills in fields. To try Wi-Fi provisioning, create an app from the SDK `wifi_input` template and send the network name and password with the PC input tool. After receiving the fields the template turns off Bluetooth and makes an HTTPS request over Wi-Fi. [Wi-Fi input template](https://github.com/No-Chicken/tinyrt-sdk/tree/main/templates/wifi_input) · [PC input tool](esp32/tools/dev/ble_input.py)

<p align="center">
  <img src="esp32/components/acc_proto/img/fig1-layers.png" alt="Accessory protocol layers shared by PogoPin UART and BLE GATT" width="90%">
</p>
</details>

<details>
<summary><b>Documentation map</b></summary>
<br>

| Task | Where |
|---|---|
| Build, flash, OTA, push assets, install apps | [tools/README.md](esp32/tools/README.md) |
| Device controls (gestures, keys, menus) | [docs/user-guide.md](esp32/docs/user-guide.md) |
| Board pins and hardware validation status | [docs/boards/s31-v2.md](esp32/docs/boards/s31-v2.md) |
| BLE transport protocol | [components/ble_ota/BLE_PROTOCOL.md](esp32/components/ble_ota/BLE_PROTOCOL.md) |
| Pogo accessories, BLE text input clients, apps that receive input | [components/acc_proto/PROTOCOL.md](esp32/components/acc_proto/PROTOCOL.md) |
| Windows simulator | [tools/simulator/README.md](esp32/tools/simulator/README.md) |

These documents are in Chinese.

</details>

<a id="ecosystem"></a>

## App and community

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/fd6a9a399503493098b0ed7504cb605c.jpg?x-image-process=image/resize,w_600/rounded-corners,r_5p/format,webp" alt="Magie app, pictures page" width="22%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/9da187306da74ce3bff6336757da8186.jpg?x-image-process=image/resize,w_600/rounded-corners,r_5p/format,webp" alt="Magie app, apps page" width="22%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/c466e28e3ecf41779d9c7e0d2f4eab18.jpg?x-image-process=image/resize,w_600/rounded-corners,r_5p/format,webp" alt="Magie app, profile page" width="22%">
</p>

**First connection:** swipe down for the quick panel on the pendant, tap the Bluetooth icon and start pairing. In the Magie app on your phone, connect to the pendant and enter the six-digit code it shows.

After pairing, send pictures or GIFs from "Pictures", pick and install mini games from "Apps", and manage the device from "Me". Installed apps appear in the pendant's app hall; tap a cover to run one. The app also supports firmware updates.

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/1e136bf62a2449169a1e1b43e9537d92.png?x-image-process=image/resize,w_1600/rounded-corners,r_3p/format,webp" alt="Magie community app square" width="75%">
</p>

| Entry | What it does |
|---|---|
| **Community** | Browse and install community apps. For publishing, see [Pack and publish](#release). |
| **WeChat mini program** | In development. |
| **Project info** | Release information at [no-chicken.com](https://no-chicken.com/). |

<a id="hardware"></a>

## Hardware

Magie uses the dual-core RISC-V **ESP32-S31** with a **466 × 466 round AMOLED touch screen** and **16 MiB flash**.

- **Interaction:** touch and physical keys, microphone, speaker, 6-axis IMU, separate RTC and a vibration motor driver.
- **Connectivity:** 2.4 GHz Wi-Fi 6 and Bluetooth LE. USB-C carries data and firmware flashing, and the 4-pin PogoPin on the back connects DIY magnetic gamepads and other accessories over UART.
- **Power:** a single Li-ion cell, with a TG28 or AXP2101 handling USB-C charging and power management.

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/c2dedcf9a1014187aa3d6308af122d0b.png?x-image-process=image/resize,w_1600/rounded-corners,r_2p/format,webp" alt="Magie hardware block diagram" width="88%">
</p>

<details>
<summary><b>Build your own</b></summary>

### Parts and soldering

The PCB, 3D-printed shell, screen, battery and other parts are listed in the bill of materials at the end of the project page. Soldering is up to you.

### Assembly

The 3D-printed shell, buttons and dust plug (soft material, 50A hardness recommended) are attached at the end of the project page and can be printed directly. The assembly order of the screen, battery and PCBA is shown in the exploded view below and in the video on the project page.

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/bd5023a533404a98bd2a0e4220b3c23a.gif" alt="Magie exploded view" width="46%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/7afc877d798b4a4cbd0ce65f7d16ae4a.jpg?x-image-process=image/resize,w_960/rounded-corners,r_4p/format,webp" alt="Assembled Magie" width="46%">
</p>

The schematic, PCB, BOM, full firmware and 3D-printed shell are on the [OSHWHub project page](https://oshwhub.com/no_chicken/project_etlsbzgc).

### Parts reference

| Part | Spec | Where to buy | Per unit | Notes |
| --- | --- | --- | --- | --- |
| PCB + components | PCB, ESP32-S31, flash, PMIC, resistors, capacitors, inductors, connectors. Exact parts in the project BOM. | [LCSC](https://www.szlcsc.com/) / [JLC](https://www.jlc.com/) | 1 set | 4 layers, 1.6 mm, 1 oz outer and 0.5 oz inner copper, stack-up JLC04161H-7628; standard free impedance (trace width and spacing tolerance ±20%). |
| Screen | 466 × 466 round AMOLED touch screen (CO5300 + CST820) | [Taobao](https://item.taobao.com/item.htm?id=816356581518&skuId=5805690645193) | 1 set | — |
| Battery | 403025 300mAh | Taobao | 1 set | Mind the thickness. 403025 is the largest that fits. |
| 3D-printed shell | Shell + 2 buttons | [JLC 3D printing](https://www.jlc-3dp.cn/) | 1 set | Print the dust plug if needed; small batches cost more per unit. |
| Self-tapping screws | M1.6 × 3 mm or M1.6 × 5 mm | [Tmall](https://detail.tmall.com/item.htm?id=751679230809&skuId=6148490272839) | Per shell holes | Tighten only until snug; too much force can crack the shell. |
| UV glue and PUR glue | — | — | As needed | UV glue for internal fixing, PUR glue for the screen. |

</details>

<a id="refs"></a>

## References

Magie uses and builds on the following open-source projects and technical material. Thanks to their authors, maintainers and communities.

- \[1\] [WebAssembly (Wasm) specification](https://webassembly.github.io/spec/core/)
- \[2\] [WebAssembly Micro Runtime (WAMR)](https://github.com/wasm-micro-runtime/wasm-micro-runtime), a lightweight WebAssembly runtime
- \[3\] [WAMR AOT Compiler (wamrc)](https://github.com/wasm-micro-runtime/wasm-micro-runtime/blob/main/wamr-compiler/README.md) and [LLVM](https://llvm.org/)
- \[4\] [LVGL](https://docs.lvgl.io/)
- \[5\] [ESP-IDF](https://github.com/espressif/esp-idf)
- \[6\] [Espressif esp_lvgl_adapter](https://github.com/espressif/esp-iot-solution/tree/master/components/display/tools/esp_lvgl_adapter)
- \[7\] [Espressif esp_codec_dev](https://github.com/espressif/esp-adf/tree/master/components/esp_codec_dev)
- \[8\] [XPowersLib](https://github.com/lewisxhe/XPowersLib)
- \[9\] [Zig toolchain](https://ziglang.org/)

<a id="license"></a>

## Contributing and license

To keep the open-source community unified and the ecosystem healthy, please follow the license. Please also avoid ad-hoc changes to the ABI, package format or protocols: forks that change them break the shared `.trpkg` packages everyone else uses. If you need a new capability, propose it and we will add it to the official release together.

For feature requests and bug reports, write a detailed description (symptoms, steps to reproduce, firmware version, logs) before opening an issue or PR.

| Part | License |
|---|---|
| Firmware, tools and docs | [GPL-3.0](LICENSE), additional terms in [ADDITIONAL-TERMS.md](ADDITIONAL-TERMS.md) |
| Hardware (schematic, PCB, 3D shell) | [CERN-OHL-S-2.0](LICENSE-HARDWARE) |
| [TinyRT](https://github.com/No-Chicken/tinyrt) and [TinyRT SDK](https://github.com/No-Chicken/tinyrt-sdk) | GPL-3.0 + TinyRT Application Exception |

- You are free to study, use and modify it, including commercially.
- If you distribute the firmware, or sell or distribute devices that run it, you must release the complete source (including your changes) under GPL-3.0, keep the original attributions and state that it is based on Magie.
- If you distribute modified hardware, you must publish the modified design files under CERN-OHL-S-2.0.
- Modified versions must be marked as modified, must not claim to be official or independently developed, and must not use the Magie or TinyRT names to suggest endorsement.
- Apps (`.trpkg`) built with the SDK are not bound by the GPL; authors choose their own license.
- By submitting a PR you agree to license your contribution under the same terms.

## Star History

<p align="center">
  <a href="https://www.star-history.com/?repos=No-Chicken%2FMagie%2CNo-Chicken%2Ftinyrt%2CNo-Chicken%2Ftinyrt-sdk&amp;type=date&amp;legend=top-left">
    <img src="https://api.star-history.com/chart?repos=No-Chicken%2FMagie%2CNo-Chicken%2Ftinyrt%2CNo-Chicken%2Ftinyrt-sdk&amp;type=date&amp;legend=top-left" alt="Star History of Magie, TinyRT and TinyRT SDK" width="88%">
  </a>
</p>

<p align="center"><sub>If you like it, a Star means a lot to us!</sub></p>

<p align="right"><a href="#top">Back to top ↑</a></p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/readme/fx/footer-dark.svg">
    <img src="docs/readme/fx/footer-light.svg" alt="Magie footer" width="100%">
  </picture>
</p>

<a id="top"></a>

<p align="center">
  <img src="docs/readme/hero.webp" alt="Magie · 魔法挂坠：把喜欢挂在身边，让创意随时开场。" width="100%">
</p>

<p align="center">
  <img src="docs/readme/fx/tagline-dark.svg#gh-dark-mode-only" alt="把喜欢挂在身边，让创意随时开场。" width="100%">
  <img src="docs/readme/fx/tagline-light.svg#gh-light-mode-only" alt="把喜欢挂在身边，让创意随时开场。" width="100%">
</p>

<p align="center">
  <img src="docs/readme/fx/badge-chip.svg" alt="ESP32-S31 · RISC-V" height="44">
  <img src="docs/readme/fx/badge-ui.svg" alt="LVGL · 466×466" height="44">
  <img src="docs/readme/fx/badge-rt.svg" alt="TinyRT · WAMR AOT" height="44">
  <a href="esp32/CHANGELOG.md"><img src="docs/readme/fx/badge-log.svg" alt="固件更新记录" height="44"></a>
</p>

<p align="center">
  <a href="https://no-chicken.com/"><img src="docs/readme/fx/btn-docs.svg" alt="项目资料" height="54"></a>
  <a href="https://oshwhub.com/no_chicken/project_etlsbzgc"><img src="docs/readme/fx/btn-oshw.svg" alt="立创开源" height="54"></a>
  <a href="https://github.com/No-Chicken/tinyrt-sdk"><img src="docs/readme/fx/btn-sdk.svg" alt="TinyRT SDK" height="54"></a>
</p>

<p align="center">
  <a href="#play">核心玩法</a> ·
  <a href="#usage">使用说明</a> ·
  <a href="#apps">轻应用开发</a> ·
  <a href="#code">代码结构</a> ·
  <a href="#ecosystem">APP 与社区</a> ·
  <a href="#hardware">硬件</a> ·
  <a href="#notes">注意事项</a>
</p>

> **Magie-魔法挂坠** 是一枚可以换上自己喜欢的图片和 GIF，也能安装应用、加载小游戏的圆屏电子挂坠。你也可以DIY开发子应用或游戏，同时你可以发布.trpkg分享给他人一键安装。当然，你也可以设计属于你自己的硬件外设，例如游戏手柄和桌搭，将Magie磁吸上去~

<p align="center">
  <img src="docs/readme/photos.webp" alt="Magie 挂在背包上与手持实拍" width="70%">
</p>

<p align="center"><img src="docs/readme/fx/divider.svg" alt="" width="100%"></p>

<a id="play"></a>

<h2>
  <img src="docs/readme/fx/h-play-dark.svg#gh-dark-mode-only" alt="核心玩法" height="52">
  <img src="docs/readme/fx/h-play-light.svg#gh-light-mode-only" alt="核心玩法" height="52">
</h2>

<p align="center">
  <img src="docs/readme/fx/device-dark.svg#gh-dark-mode-only" alt="Magie 圆屏：装饰、子应用与游戏、上拉打开菜单、下拉打开快捷栏" width="100%">
  <img src="docs/readme/fx/device-light.svg#gh-light-mode-only" alt="Magie 圆屏：装饰、子应用与游戏、上拉打开菜单、下拉打开快捷栏" width="100%">
</p>

<p align="center">
  <img src="docs/readme/fx/cards-dark.svg#gh-dark-mode-only" alt="🌸 装饰：466×466 圆形触摸屏，支持图片和 GIF 展示。左右滑动切换同类素材，长按展示屏切换图片与 GIF 模式。 🎮 子应用与游戏：在手机APP应用大厅里浏览、安装和打开独立应用。你也可以自己用AI快速开发好玩的应用，发布和分享给他人一键安装游玩~ 🧩 DIY：软硬件开源，支持无限扩展，支持外置设备，可将Magie磁吸上游戏手柄等外设通过 pogopin 上的串口进行通信" width="100%">
  <img src="docs/readme/fx/cards-light.svg#gh-light-mode-only" alt="🌸 装饰：466×466 圆形触摸屏，支持图片和 GIF 展示。左右滑动切换同类素材，长按展示屏切换图片与 GIF 模式。 🎮 子应用与游戏：在手机APP应用大厅里浏览、安装和打开独立应用。你也可以自己用AI快速开发好玩的应用，发布和分享给他人一键安装游玩~ 🧩 DIY：软硬件开源，支持无限扩展，支持外置设备，可将Magie磁吸上游戏手柄等外设通过 pogopin 上的串口进行通信" width="100%">
</p>

<p align="center">
  <img src="docs/readme/showcase.webp" alt="手势操作与应用大厅 · 手机更换展示素材 · 安装与打开小游戏 · 社区演示" width="100%">
</p>

<p align="center"><img src="docs/readme/fx/divider.svg" alt="" width="100%"></p>

<a id="usage"></a>

<h2>
  <img src="docs/readme/fx/h-usage-dark.svg#gh-dark-mode-only" alt="使用说明" height="52">
  <img src="docs/readme/fx/h-usage-light.svg#gh-light-mode-only" alt="使用说明" height="52">
</h2>

### 设备交互操作

**触摸：** 主页上拉打开菜单，可进入设置、固件升级、图片传输和应用大厅；下拉打开快捷栏，可看电量、调亮度和音量、进入蓝牙配对或关机。展示时左右滑动切换同类素材，长按在图片与 GIF 间切换。

**按键：** 长按电源键开关机。用户键默认短按返回或取消，在图片或 GIF 展示页双击进入素材删除模式，在主页长按锁定触控，锁定后再长按解锁。可在「设置 → 交互设置」调整主页长按及用户键双击、长按的功能。

运行轻应用时，从圆屏左侧或右侧边缘向内滑，可回到应用大厅。

> [!TIP]
> 完整的手势、按键与菜单说明见 [docs/user-guide.md](esp32/docs/user-guide.md)。

### 程序烧录与 OTA

首次烧录，芯片没有程序，按住Boot按键插上USB，使用[ESP烧录工具](https://www.espressif.com/zh-hans/tools-type/flash-download-tools)烧录完整.bin。后续OTA更新，则可以直接在手机APP或电脑进行蓝牙OTA更新了。如果你是开发者想要快速烧录验证你的功能，可以详见仓库的代码和说明进行USB OTA烧录。

<details>
<summary><b>烧录与 OTA 示意图</b></summary>
<br>
<p align="center">
  <img src="docs/readme/flash-ota.webp" alt="首次烧录与 OTA 更新" width="100%">
</p>
</details>

<details>
<summary><b>开发者常用命令（在 <code>esp32/</code> 目录下运行）</b></summary>
<br>

| 要做的事 | 命令 |
|---|---|
| 全烧录（测试板，串口） | `python tools/cli/flash_all.py --port COM11 [--skip-build] [--assets build/assets.bin]` |
| 固件 OTA（BLE / USB） | `python tools/cli/ota.py [--skip-build] [--transport usb --port COM11] [--pair]` |
| 素材（图片 / GIF） | `python tools/cli/assets.py push photo.png --name sunset` |
| 应用（打包 / 安装 / 管理） | `python tools/cli/app.py app.trpkg`、`python tools/cli/app.py build <应用目录> --install` |

完整用法见 [tools/README.md](esp32/tools/README.md)。

</details>

<p align="center"><img src="docs/readme/fx/divider.svg" alt="" width="100%"></p>

<a id="apps"></a>

<h2>
  <img src="docs/readme/fx/h-apps-dark.svg#gh-dark-mode-only" alt="轻应用开发与发布" height="52">
  <img src="docs/readme/fx/h-apps-light.svg#gh-light-mode-only" alt="轻应用开发与发布" height="52">
</h2>

<p align="center">
  <img src="docs/readme/fx/pipeline-dark.svg#gh-dark-mode-only" alt="获取 SDK → 编译并在电脑上预览 → pack 生成 .trpkg → USB 真机验证 → release 生成发布 ZIP → 上传到社区提交审核" width="100%">
  <img src="docs/readme/fx/pipeline-light.svg#gh-light-mode-only" alt="获取 SDK → 编译并在电脑上预览 → pack 生成 .trpkg → USB 真机验证 → release 生成发布 ZIP → 上传到社区提交审核" width="100%">
</p>

#### 获取 SDK

[Magie 固件仓](https://github.com/No-Chicken/Magie)包含两个子模块：[TinyRT](https://github.com/No-Chicken/tinyrt)负责运行轻应用，[TinyRT SDK](https://github.com/No-Chicken/tinyrt-sdk)提供开发模板、示例和打包工具。只做轻应用或小游戏，可以直接从 SDK 的 examples 开始，也可以把 SDK 文档和示例交给 AI 辅助开发。

```bash
git clone --recursive https://github.com/No-Chicken/Magie.git
```

#### 开发与真机验证

用 SDK 编译并在电脑上预览，再用 `pack` 生成面向 ESP32-S31 的 **.trpkg** 应用包。确保应用所需的 ABI 和最低固件版本与设备匹配。真机验证时，用 USB 连接电脑，在挂坠上进入「应用大厅 → + 添加」，然后在 SDK 根目录运行 `python tools/tinyrt.py install path/to/app.trpkg`，按设备提示确认后回大厅启动。

```bash
python tools/tinyrt.py install path/to/app.trpkg
```

#### 打包与发布

真机验证后，准备封面、截图、应用简介、更新说明和许可说明，用 SDK 的 `release` 命令生成 **发布 ZIP**，再上传到社区提交审核。更新已发布的应用时，记得递增 `app.json` 里的 `version`。具体要求见仓库的发布包规范。

<p align="center"><img src="docs/readme/fx/divider.svg" alt="" width="100%"></p>

<a id="code"></a>

<h2>
  <img src="docs/readme/fx/h-code-dark.svg#gh-dark-mode-only" alt="代码结构" height="52">
  <img src="docs/readme/fx/h-code-light.svg#gh-light-mode-only" alt="代码结构" height="52">
</h2>

<p align="center">
  <img src="docs/readme/fx/marquee-dark.svg#gh-dark-mode-only" alt="ESP32-S31 · ESP-IDF · FreeRTOS · LVGL · TinyRT · WAMR · WebAssembly · AOT · LLVM · Zig" width="100%">
  <img src="docs/readme/fx/marquee-light.svg#gh-light-mode-only" alt="ESP32-S31 · ESP-IDF · FreeRTOS · LVGL · TinyRT · WAMR · WebAssembly · AOT · LLVM · Zig" width="100%">
</p>

#### 软件框图

固件按界面、系统服务和板级支持分层；采集任务通过 app_bridge 传递数据，独立应用由 TinyRT / WAMR 以 AOT 方式运行。[目录与构建说明](esp32/README.md)

<p align="center">
  <img src="docs/readme/software-architecture.webp" alt="Magie 软件框图" width="100%">
</p>

<details>
<summary><b>程序分区</b></summary>
<br>

16 MiB Flash 使用双 OTA 固件槽位，图片/GIF、应用包与应用数据分别保存。安装小游戏无需重新烧录主固件。如果需要32M的 Flash，需要你们自行改一下

<p align="center">
  <img src="docs/readme/flash-partitions.webp" alt="程序分区" width="100%">
</p>
</details>

<details>
<summary><b>PogoPin 外设协议</b></summary>
<br>

背部 4 pin 接口通过 UART 连接外设，小端编码和 CRC16 校验，支持手柄输入与 DIY 双向数据；线上单帧最多 66 字节。具体详见[串口连接与完整协议](esp32/components/acc_proto/PROTOCOL.md)

<p align="center">
  <img src="docs/readme/pogopin-protocol.webp" alt="PogoPin 外设协议" width="100%">
</p>
</details>

<details>
<summary><b>文档地图</b></summary>
<br>

| 想做什么 | 看哪里 |
|---|---|
| 构建、烧录、OTA、传素材、装应用的命令 | [tools/README.md](esp32/tools/README.md) |
| 设备操作（手势、按键、菜单） | [docs/user-guide.md](esp32/docs/user-guide.md) |
| 板子引脚与硬件验证状态 | [docs/boards/s31-v2.md](esp32/docs/boards/s31-v2.md) |
| BLE 传输协议 | [components/ble_ota/BLE_PROTOCOL.md](esp32/components/ble_ota/BLE_PROTOCOL.md) |
| pogo 外设协议（手柄等）、外设开发要求 | [components/acc_proto/PROTOCOL.md](esp32/components/acc_proto/PROTOCOL.md) |
| Windows 仿真 | [tools/simulator/README.md](esp32/tools/simulator/README.md) |

</details>

<p align="center"><img src="docs/readme/fx/divider.svg" alt="" width="100%"></p>

<a id="ecosystem"></a>

<h2>
  <img src="docs/readme/fx/h-ecosystem-dark.svg#gh-dark-mode-only" alt="APP 与社区" height="52">
  <img src="docs/readme/fx/h-ecosystem-light.svg#gh-light-mode-only" alt="APP 与社区" height="52">
</h2>

<p align="center">
  <img src="docs/readme/app-screens.webp" alt="Magie APP：画面 · 应用 · 我的" width="88%">
</p>

**首次连接：** 在挂坠下拉快捷栏，点蓝牙图标并开始配对。手机在 Magie APP 中连接挂坠，按提示输入挂坠显示的六位码。

配对后，可在「画面」发送图片或动图，在「应用」挑选并安装小游戏，在「我的」管理设备。应用装好后，在挂坠的「应用大厅」点封面运行。APP 也支持固件升级。

<p align="center">
  <img src="docs/readme/community.webp" alt="社区" width="100%">
</p>

| 入口 | 能做什么 |
|---|---|
| **社区** | 浏览、安装社区里的轻应用；开发者发布流程见[打包与发布](#apps)。 |
| **微信小程序** | 开发中，敬请期待。 |
| **项目资料** | 相关发布信息见[项目资料](https://no-chicken.com/)。 |

<p align="center"><img src="docs/readme/fx/divider.svg" alt="" width="100%"></p>

<a id="hardware"></a>

<h2>
  <img src="docs/readme/fx/h-hardware-dark.svg#gh-dark-mode-only" alt="硬件功能" height="52">
  <img src="docs/readme/fx/h-hardware-light.svg#gh-light-mode-only" alt="硬件功能" height="52">
</h2>

<p align="center">
  <img src="docs/readme/fx/specs-dark.svg#gh-dark-mode-only" alt="466×466 圆形 AMOLED 触摸屏 · ESP32-S31 双核 RISC-V · 16 MiB Flash 双 OTA · Wi-Fi 6 / 蓝牙 LE · PogoPin UART 单帧最多 66 字节 · TinyRT / WAMR AOT" width="100%">
  <img src="docs/readme/fx/specs-light.svg#gh-light-mode-only" alt="466×466 圆形 AMOLED 触摸屏 · ESP32-S31 双核 RISC-V · 16 MiB Flash 双 OTA · Wi-Fi 6 / 蓝牙 LE · PogoPin UART 单帧最多 66 字节 · TinyRT / WAMR AOT" width="100%">
</p>

Magie 采用双核 RISC-V 主控 **ESP32-S31**，搭配 **466 × 466 圆形 AMOLED 触摸屏** 和 **16 MiB Flash**。

- **交互：** 支持触摸和实体按键，配有麦克风、扬声器、六轴 IMU 和独立 RTC，提供振动马达驱动。
- **连接：** 支持 2.4 GHz Wi-Fi 6 和蓝牙 LE；USB-C 可传数据和烧录固件，背面 4 针 PogoPin 通过 UART 可连接 DIY 磁吸手柄等外设。
- **供电：** 单个锂电池供电，TG28 或 AXP2101 负责 USB-C 充电与电源管理。

<p align="center">
  <img src="docs/readme/hardware-block-diagram.webp" alt="硬件框图" width="92%">
</p>

<details>
<summary><b>复刻说明</b></summary>

#### 物料下单与焊接

PCB，3D打印外壳，屏幕和电池等物料表清单详见文章底部物料表。焊接就不用多说了，相信各位焊武帝~

#### 外壳组装

外壳 3D 打印件、按钮 3D 打印件、防尘塞软胶件(软胶推荐50A硬度)，已在文末附件提供，可以直接打印。屏幕、电池与 PCBA 的装配顺序详见这个爆炸图或者文末视频。

<p align="center">
  <img src="docs/readme/assembly.webp" alt="装配爆炸图与装配实物" width="100%">
</p>

工程原理图、PCB、BOM、整机固件与外壳 3D 打印件见 [立创开源工程页](https://oshwhub.com/no_chicken/project_etlsbzgc)。

#### 物料购买参考表

| 参数类别 | 规格 | 购买链接 | 单机数量 | 备注 |
| --- | --- | --- | --- | --- |
| PCB + 基础元器件 | PCB、ESP32-S31、Flash、电源管理芯片、电阻、电容、电感、连接器等，具体型号见工程 BOM。 | [立创商城](https://www.szlcsc.com/) / [嘉立创](https://www.jlc.com/) | 1 套 | 4 层板，板厚 1.6 mm，外层 1 oz、内层 0.5 oz，叠层 JLC04161H-7628；常规免费阻抗（线宽、线距公差 ±20%）。 |
| 屏幕 | 466 × 466 圆形 AMOLED 触摸屏（CO5300 + CST820） | [淘宝](https://item.taobao.com/item.htm?id=816356581518&skuId=5805690645193) | 1 套 | — |
| 电池 | 403025 300mAh | 淘宝 | 1 套 | 注意厚度，403025是我试过能放最大的电池了 |
| 3D 打印外壳 | 外壳 + 2 个按键 | [嘉立创 3D 打印](https://www.jlc-3dp.cn/) | 1 套 | 防尘塞按需打印，小批量单价较高。 |
| 自攻螺丝 | M1.6 × 3 mm 或 M1.6 × 5 mm | [淘宝](https://detail.tmall.com/item.htm?id=751679230809&skuId=6148490272839) | 按外壳孔位 | 拧到固定即可，用力过猛容易损坏外壳。 |
| UV 胶和 PUR 胶 | — | — | 按需 | UV 胶用于内部固定，PUR 胶用于固定屏幕。 |

</details>

<p align="center"><img src="docs/readme/fx/divider.svg" alt="" width="100%"></p>

<a id="notes"></a>

<h2>
  <img src="docs/readme/fx/h-notes-dark.svg#gh-dark-mode-only" alt="注意事项" height="52">
  <img src="docs/readme/fx/h-notes-light.svg#gh-light-mode-only" alt="注意事项" height="52">
</h2>

> [!IMPORTANT]
> 请尽量使用我们官方提供的固件，手机APP中更新或者网站中发布的，二次开发的固件可能会适配不上轻应用与游戏。

> [!TIP]
> 首次装配与烧录前核对屏幕连接、电池连接和结构件配合。

> [!WARNING]
> **焊接与装配** 0402比较难焊接，热风枪吹的时候请小心吹不要吹飞了

> [!CAUTION]
> **警告** TG28和AXP2101都是通用的，但注意电源配置，DC-DC1出电3.3V即可。芯片出厂配置不同可能会导致PMIC异常！

<a id="refs"></a>

<h2>
  <img src="docs/readme/fx/h-refs-dark.svg#gh-dark-mode-only" alt="参考资料" height="52">
  <img src="docs/readme/fx/h-refs-light.svg#gh-light-mode-only" alt="参考资料" height="52">
</h2>

Magie 的开发使用并参考了以下开源项目与技术资料。感谢相关作者、维护者和社区的贡献！

- \[1\] [WebAssembly（Wasm）官方规范](https://webassembly.github.io/spec/core/)
- \[2\] [WebAssembly Micro Runtime（WAMR）](https://github.com/wasm-micro-runtime/wasm-micro-runtime)轻量级 WebAssembly 运行时。
- \[3\] [WAMR AOT Compiler (wamrc)](https://github.com/wasm-micro-runtime/wasm-micro-runtime/blob/main/wamr-compiler/README.md) 与 [LLVM](https://llvm.org/)
- \[4\] [LVGL](https://docs.lvgl.io/)
- \[5\] [ESP-IDF](https://github.com/espressif/esp-idf)
- \[6\] [Espressif esp_lvgl_adapter](https://github.com/espressif/esp-iot-solution/tree/master/components/display/tools/esp_lvgl_adapter)
- \[7\] [Espressif esp_codec_dev](https://github.com/espressif/esp-adf/tree/master/components/esp_codec_dev)
- \[8\] [XPowersLib](https://github.com/lewisxhe/XPowersLib)
- \[9\] [Zig 工具链](https://ziglang.org/)
- \[10\] [Moji 项目文档风格 - 阿慕希博主](https://oshwhub.com/movecall/moji2)

<h2>
  <img src="docs/readme/fx/h-stars-dark.svg#gh-dark-mode-only" alt="Star History" height="52">
  <img src="docs/readme/fx/h-stars-light.svg#gh-light-mode-only" alt="Star History" height="52">
</h2>

<p align="center">
  <a href="https://star-history.com/#No-Chicken/Magie&No-Chicken/tinyrt&No-Chicken/tinyrt-sdk&Date">
    <img src="https://api.star-history.com/svg?repos=No-Chicken/Magie,No-Chicken/tinyrt,No-Chicken/tinyrt-sdk&type=Date&theme=dark" alt="Star History Chart" width="88%">
  </a>
</p>

<p align="center">
  <sub>喜欢的话点个 Star，就是对我们最大的鼓励！</sub>
</p>

<p align="right"><a href="#top">回到顶部 ↑</a></p>

<p align="center">
  <img src="docs/readme/fx/footer-dark.svg#gh-dark-mode-only" alt="把喜欢挂在身边，让创意随时开场。" width="100%">
  <img src="docs/readme/fx/footer-light.svg#gh-light-mode-only" alt="把喜欢挂在身边，让创意随时开场。" width="100%">
</p>

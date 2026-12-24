<a id="top"></a>

<p align="right"><b>中文</b> | <a href="README_EN.md">English</a></p>

<h1 align="center">Magie</h1>

<p align="center">一款支持无限 DIY 的电子挂坠。</p>

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL3.0-green" alt="GPL-3.0">
  <img src="https://img.shields.io/badge/MCU-ESP32S31-lightblue" alt="ESP32-S31">
  <img src="https://img.shields.io/badge/UI-LVGL_v9-red" alt="LVGL 9">
  <img src="https://img.shields.io/badge/OS-FreeRTOS-green" alt="FreeRTOS">
  <a href="https://github.com/No-Chicken/Magie/stargazers"><img src="https://img.shields.io/github/stars/No-Chicken/Magie.svg" alt="GitHub Stars"></a>
</p>

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/702b89f3b88e40d7991adf2eee0f62c4.png?x-image-process=image/resize,w_1800/rounded-corners,r_6p/format,webp" alt="Magie 魔法挂坠" width="100%">
</p>

<p align="center">
  <a href="#play">核心玩法</a> ·
  <a href="#usage">使用说明</a> ·
  <a href="#apps">轻应用开发</a> ·
  <a href="#code">代码结构</a> ·
  <a href="#ecosystem">APP 与社区</a> ·
  <a href="#hardware">硬件</a> ·
  <a href="#license">开源协议</a>
</p>

**Magie-魔法挂坠** 是一枚可以换上自己喜欢的图片和 GIF，也能安装应用、加载小游戏的圆屏电子挂坠。你也可以DIY开发子应用或游戏，同时你可以发布.trpkg分享给他人一键安装。当然，你也可以设计属于你自己的硬件外设，例如游戏手柄和桌搭，将Magie磁吸上去~

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/88349d020f4247e8aed412e6bd4775b3.jpg?x-image-process=image/resize,w_900/rounded-corners,r_4p/format,webp" alt="挂在背包上的 Magie" width="32%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/83b48be4113b4fb69d6d9d8a115221a3.jpg?x-image-process=image/resize,w_900/rounded-corners,r_4p/format,webp" alt="手持 Magie 实拍" width="32%">
</p>

<a id="play"></a>

## 核心玩法

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/2772030cd0d3466baa439fbfa72f2e9b.gif" alt="Magie 手势操作与应用大厅" width="400">
</p>

<p align="center">
  <a href="https://image.lceda.cn/oshwhub/pullImage/ff58ffaf229449a5a4b010219bf2d719.gif">手机更换展示素材</a> ·
  <a href="https://image.lceda.cn/oshwhub/pullImage/7c7a2bc69c184d9fb7ff0adaa650bbac.gif">安装与打开小游戏</a> ·
  <a href="https://image.lceda.cn/oshwhub/pullImage/995173947ef0420aa991e63fb00d48b1.gif">社区演示</a>
</p>

<a id="usage"></a>

## 使用说明

### 设备交互操作

**触摸：** 主页上拉打开菜单，可进入设置、固件升级、图片传输和应用大厅；下拉打开快捷栏，可看电量、调亮度和音量、进入蓝牙配对或关机。展示时左右滑动切换同类素材，长按在图片与 GIF 间切换。

**按键：** 右侧下键是电源键，长按开关机。上键是用户键，默认短按返回或取消，在图片或 GIF 展示页双击进入素材删除模式，在主页长按锁定触控，锁定后再长按解锁。可在「设置 → 交互设置」调整主页长按及用户键双击、长按的功能。

运行轻应用时，从圆屏左侧或右侧边缘向内滑，默认回到应用大厅。支持自定义侧滑的应用可以用这个手势打开自己的菜单。长按用户键可退出应用。

> [!TIP]
> 完整的手势、按键与菜单说明见 [docs/user-guide.md](esp32/docs/user-guide.md)。

### 程序烧录与 OTA

首次烧录，芯片没有程序，按住Boot按键插上USB，使用[ESP烧录工具](https://www.espressif.com/zh-hans/tools-type/flash-download-tools)烧录完整.bin。后续进入「固件升级」，可用已配对的手机或电脑通过蓝牙升级，也可用电脑通过 USB 升级。

<details>
<summary><b>烧录与 OTA 示意图</b></summary>
<br>
<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/11ffbaccbafa4f64aa7d649e06ddb8d7.png?x-image-process=image/resize,w_960/rounded-corners,r_4p/format,webp" alt="ESP 烧录工具界面" width="46%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/1c34d84ed1384b6683a48e32a46bbf29.png?x-image-process=image/resize,w_960/rounded-corners,r_4p/format,webp" alt="通过 Magie APP 进行 OTA 升级" width="46%">
</p>
</details>

<details>
<summary><b>开发者常用命令（在 <code>esp32/</code> 目录下运行）</b></summary>
<br>

| 要做的事 | 命令 |
|---|---|
| 全烧录（测试板，串口） | `python tools/cli/flash_all.py --port COM11 [--skip-build] [--assets build/assets.bin]` |
| 固件 OTA | `python tools/cli/ota.py --transport ble`；`python tools/cli/ota.py --transport usb --port COM11` |
| 素材（图片 / GIF） | `python tools/cli/assets.py push photo.png --name sunset` |
| 应用（打包 / 安装 / 管理） | `python tools/cli/app.py app.trpkg`、`python tools/cli/app.py build <应用目录> --install` |

完整用法见 [tools/README.md](esp32/tools/README.md)。

</details>

<a id="apps"></a>

## 轻应用开发与发布

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/readme/fx/pipeline-dark.svg">
    <img src="docs/readme/fx/pipeline-light.svg" alt="获取 SDK，编译并在电脑上预览，打包 .trpkg，USB 真机验证，生成发布 ZIP，上传社区审核" width="100%">
  </picture>
</p>

### 获取 SDK

[Magie 固件仓](https://github.com/No-Chicken/Magie)包含两个子模块：[TinyRT](https://github.com/No-Chicken/tinyrt)负责运行轻应用，[TinyRT SDK](https://github.com/No-Chicken/tinyrt-sdk)提供开发模板、示例和打包工具。只做轻应用或小游戏，可以直接从 SDK 的 examples 开始，也可以把 SDK 文档和示例交给 AI 辅助开发。

```bash
git clone --recursive https://github.com/No-Chicken/Magie.git
```

### 开发与真机验证

用 SDK 编译并在电脑上预览，再用 `pack` 生成面向 ESP32-S31 的 **.trpkg** 应用包。确保应用所需的 ABI 和最低固件版本与设备匹配。真机验证时，用 USB 连接电脑，在挂坠上进入「应用大厅 → + 添加」，然后在 SDK 根目录运行 `python tools/tinyrt.py install path/to/app.trpkg`，安装完成后回到大厅启动。

```bash
python tools/tinyrt.py install path/to/app.trpkg
```

<a id="release"></a>

### 打包与发布

真机验证后，准备封面、截图、应用简介、更新说明和许可说明，用 SDK 的 `release` 命令生成 **发布 ZIP**，再上传到社区提交审核。更新已发布的应用时，记得递增 `app.json` 里的 `version`。具体要求见仓库的发布包规范。

<a id="code"></a>

## 代码结构

### 软件框图

固件按界面、系统服务和板级支持分层；采集任务通过 app_bridge 传递数据，独立应用由 TinyRT / WAMR 以 AOT 方式运行。[固件架构与构建](esp32/README.md) · [子模块与 WAMR 源码](docs/README.md#准备固件源码)

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/228118a3bd1f402f9396f1f44505f6ef.png?x-image-process=image/resize,w_1600/rounded-corners,r_2p/format,webp" alt="Magie 软件框图" width="90%">
</p>

<details>
<summary><b>程序分区</b></summary>
<br>

16 MiB Flash 有两个 OTA 固件槽。图片和 GIF、轻应用包、应用存档各有独立分区，安装小游戏无需重刷固件。若改用 32 MiB Flash，还要同步调整芯片配置、分区表和 [BSP 容量与布局校验](esp32/README.md#flash-分区)。

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/6450843387d24bb9a91bb62cb9d7bc48.png?x-image-process=image/resize,w_1600/rounded-corners,r_2p/format,webp" alt="Magie 16 MiB Flash 程序与数据分区" width="90%">
</p>
</details>

<details>
<summary><b>外设输入（PogoPin、USB 与 BLE）</b></summary>
<br>

背部 4 pin PogoPin 通过 UART 连接手柄、文本输入外设和 DIY 底座。电脑也能通过 USB-C 数据线给前台轻应用发送手柄状态和文字，无需蓝牙配对。三种连接共用 `acc_proto` 报文。[USB 输入工具](esp32/tools/dev/usb_input.py) · [外设协议](esp32/components/acc_proto/PROTOCOL.md)

从固件 0.4.17 起，持有 `REMOTE_INPUT` 权限的前台轻应用可以按需打开 BLE 输入窗口，让已绑定的客户端填写字段。要试 Wi-Fi 配网，在 SDK 中用 `wifi_input` 模板创建轻应用，再用电脑端输入工具发送网络名称和密码。模板收完字段后关闭蓝牙，再通过 Wi-Fi 发起 HTTPS 请求。[Wi-Fi 输入模板](https://github.com/No-Chicken/tinyrt-sdk/tree/main/templates/wifi_input) · [电脑输入工具](esp32/tools/dev/ble_input.py)

<p align="center">
  <img src="esp32/components/acc_proto/img/fig1-layers.png" alt="PogoPin UART 和 BLE GATT 共用的外设协议分层" width="90%">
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
| 开发 pogo 外设、BLE 文本输入客户端或接收输入的轻应用 | [components/acc_proto/PROTOCOL.md](esp32/components/acc_proto/PROTOCOL.md) |
| Windows 仿真 | [tools/simulator/README.md](esp32/tools/simulator/README.md) |

</details>

<a id="ecosystem"></a>

## APP 与社区

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/fd6a9a399503493098b0ed7504cb605c.jpg?x-image-process=image/resize,w_600/rounded-corners,r_5p/format,webp" alt="Magie APP 画面页" width="22%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/9da187306da74ce3bff6336757da8186.jpg?x-image-process=image/resize,w_600/rounded-corners,r_5p/format,webp" alt="Magie APP 应用页" width="22%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/c466e28e3ecf41779d9c7e0d2f4eab18.jpg?x-image-process=image/resize,w_600/rounded-corners,r_5p/format,webp" alt="Magie APP 我的页面" width="22%">
</p>

**首次连接：** 在挂坠下拉快捷栏，点蓝牙图标并开始配对。手机在 Magie APP 中连接挂坠，按提示输入挂坠显示的六位码。

配对后，可在「画面」发送图片或动图，在「应用」挑选并安装小游戏，在「我的」管理设备。应用装好后，在挂坠的「应用大厅」点封面运行。APP 也支持固件升级。

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/1e136bf62a2449169a1e1b43e9537d92.png?x-image-process=image/resize,w_1600/rounded-corners,r_3p/format,webp" alt="Magie 社区应用广场" width="75%">
</p>

| 入口 | 能做什么 |
|---|---|
| **社区** | 浏览、安装社区里的轻应用；开发者发布流程见[打包与发布](#release)。 |
| **微信小程序** | 开发中，敬请期待。 |
| **项目资料** | 相关发布信息见[项目资料](https://no-chicken.com/)。 |

<a id="hardware"></a>

## 硬件功能

Magie 采用双核 RISC-V 主控 **ESP32-S31**，搭配 **466 × 466 圆形 AMOLED 触摸屏** 和 **16 MiB Flash**。

- **交互：** 支持触摸和实体按键，配有麦克风、扬声器、六轴 IMU 和独立 RTC，提供振动马达驱动。
- **连接：** 支持 2.4 GHz Wi-Fi 6 和蓝牙 LE；USB-C 可传数据和烧录固件，背面 4 针 PogoPin 通过 UART 可连接 DIY 磁吸手柄等外设。
- **供电：** 单个锂电池供电，TG28 或 AXP2101 负责 USB-C 充电与电源管理。

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/c2dedcf9a1014187aa3d6308af122d0b.png?x-image-process=image/resize,w_1600/rounded-corners,r_2p/format,webp" alt="Magie 硬件框图" width="88%">
</p>

<details>
<summary><b>复刻说明</b></summary>

### 物料下单与焊接

PCB，3D打印外壳，屏幕和电池等物料表清单详见文章底部物料表。焊接就不用多说了，相信各位焊武帝~

### 外壳组装

外壳 3D 打印件、按钮 3D 打印件、防尘塞软胶件(软胶推荐50A硬度)，已在文末附件提供，可以直接打印。屏幕、电池与 PCBA 的装配顺序详见这个爆炸图或者文末视频。

<p align="center">
  <img src="https://image.lceda.cn/oshwhub/pullImage/bd5023a533404a98bd2a0e4220b3c23a.gif" alt="Magie 装配爆炸图" width="46%">&nbsp;
  <img src="https://image.lceda.cn/oshwhub/pullImage/7afc877d798b4a4cbd0ce65f7d16ae4a.jpg?x-image-process=image/resize,w_960/rounded-corners,r_4p/format,webp" alt="Magie 装配实物" width="46%">
</p>

工程原理图、PCB、BOM、整机固件与外壳 3D 打印件见 [立创开源工程页](https://oshwhub.com/no_chicken/project_etlsbzgc)。

### 物料购买参考表

| 参数类别 | 规格 | 购买链接 | 单机数量 | 备注 |
| --- | --- | --- | --- | --- |
| PCB + 基础元器件 | PCB、ESP32-S31、Flash、电源管理芯片、电阻、电容、电感、连接器等，具体型号见工程 BOM。 | [立创商城](https://www.szlcsc.com/) / [嘉立创](https://www.jlc.com/) | 1 套 | 4 层板，板厚 1.6 mm，外层 1 oz、内层 0.5 oz，叠层 JLC04161H-7628；常规免费阻抗（线宽、线距公差 ±20%）。 |
| 屏幕 | 466 × 466 圆形 AMOLED 触摸屏（CO5300 + CST820） | [淘宝](https://item.taobao.com/item.htm?id=816356581518&skuId=5805690645193) | 1 套 | — |
| 电池 | 403025 300mAh | 淘宝 | 1 套 | 注意厚度，403025是我试过能放最大的电池了 |
| 3D 打印外壳 | 外壳 + 2 个按键 | [嘉立创 3D 打印](https://www.jlc-3dp.cn/) | 1 套 | 防尘塞按需打印，小批量单价较高。 |
| 自攻螺丝 | M1.6 × 3 mm 或 M1.6 × 5 mm | [淘宝](https://detail.tmall.com/item.htm?id=751679230809&skuId=6148490272839) | 按外壳孔位 | 拧到固定即可，用力过猛容易损坏外壳。 |
| UV 胶和 PUR 胶 | — | — | 按需 | UV 胶用于内部固定，PUR 胶用于固定屏幕。 |

</details>

<a id="refs"></a>

## 参考资料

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

<a id="license"></a>

## 参与贡献与开源协议

为了保持开源社区统一和良好的生态，请遵守开源协议。同时请尽量不要自行随意魔改 ABI、包格式和通信协议，否则别人就无法使用统一的 `.trpkg` 应用包。需要新能力请提出来，我们一起加进正式版本。

有需求或 Bug 反馈，请写清楚详细说明（现象、复现步骤、固件版本、日志）再提 Issue 或 PR。

| 部分 | 许可 |
|---|---|
| 固件、工具与文档 | [GPL-3.0](LICENSE)，附加条款见 [ADDITIONAL-TERMS.md](ADDITIONAL-TERMS.md) |
| 硬件（原理图、PCB、3D 外壳） | [CERN-OHL-S-2.0](LICENSE-HARDWARE) |
| [TinyRT](https://github.com/No-Chicken/tinyrt) 与 [TinyRT SDK](https://github.com/No-Chicken/tinyrt-sdk) | GPL-3.0 + TinyRT 应用例外 |

- 可以自由学习、使用、修改，也可以商用。
- 分发固件，或销售、分发搭载固件的设备时，必须以 GPL-3.0 公开完整源码（含你的修改），保留原作者署名，并注明基于 Magie。
- 分发修改过的硬件时，必须按 CERN-OHL-S-2.0 公开修改后的设计文件。
- 修改版须标明改动，不得声称是官方版本或自研，不得用 Magie、TinyRT 的名称暗示官方。
- 用 SDK 开发的轻应用（`.trpkg`）不受 GPL 约束，作者可自选许可。
- 提交 PR 即表示同意你的贡献以相同协议发布。

## Star History

<p align="center">
  <a href="https://www.star-history.com/?repos=No-Chicken%2FMagie%2CNo-Chicken%2Ftinyrt%2CNo-Chicken%2Ftinyrt-sdk&amp;type=date&amp;legend=top-left">
    <img src="https://api.star-history.com/chart?repos=No-Chicken%2FMagie%2CNo-Chicken%2Ftinyrt%2CNo-Chicken%2Ftinyrt-sdk&amp;type=date&amp;legend=top-left" alt="Magie、TinyRT 与 TinyRT SDK 的 Star History" width="88%">
  </a>
</p>

<p align="center"><sub>喜欢的话点个 Star，就是对我们最大的鼓励！</sub></p>

<p align="right"><a href="#top">回到顶部 ↑</a></p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/readme/fx/footer-dark.svg">
    <img src="docs/readme/fx/footer-light.svg" alt="把喜欢挂在身边，让创意随时开场。 Magie · 魔法挂坠" width="100%">
  </picture>
</p>

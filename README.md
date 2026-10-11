# EEBadge

466×466 圆屏电子吧唧：图片与 GIF 展示、快捷设置、独立游戏安装，以及 BLE / USB 固件升级。支持 ESP32-S3 V1 和 ESP32-S31 V2，共用产品界面与服务，通过板级配置选择驱动、引脚和芯片目标。

## 当前主线

| 项目 | 当前来源 / 状态 |
|---|---|
| 固件 | [esp32/VERSION](esp32/VERSION)，当前 0.0.6 |
| TinyRT 运行时 | [esp32/tinyrt/VERSION](esp32/tinyrt/VERSION)，当前 0.0.4 |
| 应用 SDK | [esp32/tinyrt-sdk/VERSION](esp32/tinyrt-sdk/VERSION)，当前 0.0.5 |
| Bird | [Flappy Bird](esp32/tinyrt-sdk/examples/flappy/README.md)，应用版本 5 |
| Wave | [Wave](esp32/tinyrt-sdk/examples/wave_sim/README.md)，应用版本 11，40×40 网格、400 粒子的二维水面效果 |
| 协议 | Guest ABI、签名包格式、包库格式和 BLE schema 均为 1；应用版本独立递增 |

版本以对应 `VERSION` 和应用 `app.json.version` 为准。Wave 的后续三维球体改进尚未交付，实验数据不代表当前版本能力。

主菜单为主图（图库）、设置、游戏（应用大厅）、升级与传图。设置包含模块版本、语言、BLE / USB 传输通道、交互映射、锁屏时间、充电屏保开关和恢复设置。番茄钟、天气、旧调试页，以及旧 SDK 的 counter、snake、NES 等示例已退役；旧实现可查 Git 历史。

## 仓库结构与克隆

| 路径 | 职责 |
|---|---|
| [esp32](esp32/README.md) | 板级驱动、产品服务、LVGL 界面、素材、OTA 与 TinyRT 集成 |
| [esp32/tinyrt](https://github.com/No-Chicken/tinyrt) | 签名包、原子包库、应用生命周期、WAMR、ABI / 协议契约与主机测试 |
| [esp32/tinyrt-sdk](https://github.com/No-Chicken/tinyrt-sdk) | 应用模板、编译、预览、打包、BLE 客户端及 Bird / Wave 源码 |
| [app](app/README.md) | 微信小程序通信原型；真实手机兼容性仍需独立验收 |

两个子仓使用 Git submodule 固定提交。SDK 的 `contracts/source.json` 固定核心契约来源；不要在未验证的情况下切换子模块并更新父仓指针。

```powershell
git clone --branch main --recurse-submodules https://github.com/No-Chicken/EEBadge.git
cd EEBadge
# 已有克隆更新依赖：
git submodule sync --recursive
git submodule update --init --recursive
python esp32/tinyrt/scripts/fetch_wamr.py
```

## 使用与传输

- **图片 / GIF**：展示页切换与删除素材；素材保存在专用 EEAS / EEGF 分区，编码在发送端完成。见 [压力测试步骤](esp32/tools/STRESS_TESTING.md)。
- **游戏**：应用大厅点击 `+` 开启 BLE 接收，安装签名 `.trpkg`，点击封面启动；长按中央卡片确认卸载。ZIP 是分享容器，应先解压其中的应用包。见 [应用大厅说明](esp32/tools/APPS_TESTING.md)。
- **固件**：设置中选 BLE 或 USB，再进入升级与传图页面；两种通道共用校验、写入和接收界面，等待超时为 120 秒。USB 当前只接收固件 `.bin`；图片和应用包仍通过 BLE。Wi-Fi 通道已移除。见 [双通道操作](esp32/tools/OTA_TRANSPORTS.md)。
- **版本查询**：设置的版本行显示固件版本，点击查看固件、TinyRT、SDK；同一信息可通过 BLE / USB 查询。子应用版本、大小和身份由应用管理接口单独读取。

设备游戏使用与目标匹配的 AOT 包。S3 为 Xtensa，S31 为 RISC-V，机器码不能通用；安装后用 `selected_backend=2`、`fallback_reason=0` 核对后端。桌面预览使用 WAMR 解释器，其耗时不能当作设备帧率。

应用信任由产品配置提供。公开开发钥只用于 `demo.` 开发包，不能证明作者身份；量产需配置受控发布钥。固件 OTA 签名与应用包签名相互独立。

## 构建与应用开发

当前使用 ESP-IDF 6.1，已包含 `esp32s31`。Windows 本机通过 EIM 激活工具链，使用未提交的 `esp32/build_utf8.bat` 构建；换机器先按 [固件说明](esp32/README.md#构建--烧录) 准备环境与签名配置。

```powershell
Set-Location esp32
# 以下增量命令要求目录已正确配置目标、签名与 AOT 信任参数。
.\build_utf8.bat -B build build
.\build_utf8.bat -B build-s31-v2 build
```

S3 与 S31 使用独立构建目录，不可互换产物。S31 的完整配置入口见 [S31 V2](esp32/docs/boards/s31-v2.md)。普通固件 `.bin` 是应用槽镜像；`factory.bin` 是初始化整机镜像，两者烧录地址不同。交付文件以实际发布附件为准，本地构建产物不随源码提交。

SDK 开发不依赖 ESP-IDF，使用 Python、Zig / Clang 和 WAMR runner；Pillow 等依赖需装到运行工具的同一个 Python 环境：

```powershell
Set-Location tinyrt-sdk
python -m pip install -r requirements.txt
python tools/tinyrt.py build examples/flappy --cc path/to/zig.exe
python tools/tinyrt.py run examples/flappy --runner path/to/tinyrt-run.exe --frames 0,3300
# --target 按设备选 esp32s3 或 esp32s31，wamrc 必须匹配 SDK 固定的目标工具链。
python tools/tinyrt.py pack examples/flappy --aot --target esp32s31 --development-key --wamrc path/to/wamrc.exe
```

完整创建、预览、发布 ZIP 与安装流程见 [SDK README](esp32/tinyrt-sdk/README.md)。接口以 SDK 固定的契约为准。

## Flash 与升级边界

两款板使用 16 MiB Flash，布局分别由对应 CSV 定义：

| 项目 | S3 V1 | S31 V2 |
|---|---|---|
| 分区表 | [partitions_16mb.csv](esp32/partitions/partitions_16mb.csv) | [partitions_16mb_s31.csv](esp32/partitions/partitions_16mb_s31.csv) |
| 双 OTA 槽 | 每槽 3 MiB | 每槽 3.5 MiB |
| 素材 storage | 5 MiB | 5 MiB |
| 应用包库 | 4992 KiB | 3968 KiB |
| 应用状态 NVS | 64 KiB | 64 KiB |

最多安装 16 个应用，单包上限 2 MiB；原子更新还需要连续暂存空间。S31 包库无法同时容纳两个完整 2 MiB 包，不能据单包上限承诺最大包可原子更新。应用私有 KV 为每应用 16 个 i32，尚无通用私有文件系统；storage 虽使用 spiffs 分区 subtype，内容仍是 EEAS / EEGF，不能按文件系统格式化。

普通 OTA 只更新备用应用槽，不能修改分区表。跨布局迁移需要备份与数据搬移；初始化整机镜像会覆盖原数据。见 [交付说明](esp32/tools/TINYRT_DEVELOPER_RELEASE.md) 和 [布局迁移](esp32/tools/OTA_TRANSPORTS.md#当前布局与未来安全迁移)。

## 验证与维护

- [固件架构与板级状态](esp32/README.md)、[UI 规范](esp32/components/ui/README.md)、[Windows 仿真](esp32/tools/simulator/README.md)。
- [产品回归](esp32/tests/tinyrt/README.md)、[UI 回归](esp32/tools/ui_tests/README.md)、[压力测试步骤](esp32/tools/STRESS_TESTING.md)。
- 日期命名的设计、计划和测量报告保留当时状态；判断当前功能先看主线源码、版本文件与当前操作文档。

跨仓变更先验证并推送 core / SDK，再更新 EEBadge 子模块指针。main 保存可获取的已验证组合；临时分支完成后清理远端。私钥、设备备份、配对 PIN、工具链和构建缓存不提交。

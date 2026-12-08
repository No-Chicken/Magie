# Magie 固件（ESP32-S31 V2）

466×466 圆屏 LVGL 固件支持图片 / GIF 展示、快捷设置、TinyRT 独立应用和 BLE / USB 固件升级。素材和应用可经 BLE 或 USB 安装。板级差异集中在 BSP 和 `boards/magie_s31_v2/board.h`。设备只运行 AOT 应用。

版本以文件为准，不在文档里抄数字：固件 [`VERSION`](VERSION)、运行时 `tinyrt/VERSION`、SDK `tinyrt-sdk/VERSION`；变更记录见 [CHANGELOG.md](CHANGELOG.md)。

## 文档地图

| 想做什么 | 看哪里 |
|---|---|
| 构建、烧录、OTA、传素材、装应用的命令 | [tools/README.md](tools/README.md) |
| 设备操作（手势、按键、菜单） | [docs/user-guide.md](docs/user-guide.md) |
| 板子引脚与硬件验证状态 | [docs/boards/s31-v2.md](docs/boards/s31-v2.md) |
| UI 层 API、页面规范与硬性限制 | [components/ui/README.md](components/ui/README.md) |
| BLE 传输协议 | [components/ble_ota/BLE_PROTOCOL.md](components/ble_ota/BLE_PROTOCOL.md) |
| pogo 手柄、串口或 BLE 外部文本输入 | [acc_proto 协议](components/acc_proto/PROTOCOL.md)、[Wi-Fi 输入模板](tinyrt-sdk/templates/wifi_input/README.md) |
| USB 调试桥 EEDB（开发固件，点屏、按键、截屏、控件树，给 AI / 自动化测试用） | [tools/docs/EEDB.md](tools/docs/EEDB.md) |
| 素材目录 / bank 格式 | [components/asset_store/README.md](components/asset_store/README.md)、[components/gif_player/README.md](components/gif_player/README.md) |
| 应用大厅、应用安装 | [tools/docs/APPS_TESTING.md](tools/docs/APPS_TESTING.md)；AOT profile 与构建变量见 [components/svc/TINYRT_PROFILE.md](components/svc/TINYRT_PROFILE.md) |
| BLE / USB 双通道与容量 | [tools/docs/OTA_TRANSPORTS.md](tools/docs/OTA_TRANSPORTS.md) |
| 主机测试 / Windows 仿真 | [tests/host/README.md](tests/host/README.md)、[tools/simulator/README.md](tools/simulator/README.md) |

## 目录结构

| 路径 | 职责 |
|---|---|
| `main/` | 开机顺序（`app_main`），只做编排 |
| `components/bsp_magie/` | 板级支持包：每个外设一个 `bsp_<part>.c/.h`；`boards/<board>/board.h` 放引脚与装配的器件 |
| `components/svc/` | 业务服务：设置（NVS）、电源策略、时间、素材、OTA、TinyRT 应用服务 |
| `components/app/` | 采集任务（IMU、PMIC、按键），把硬件数据推给 UI |
| `components/app_bridge/` | `app` 与 `ui` 之间的叶子层：事件总线、最新值快照、应用帧交换 |
| `components/ui/` | LVGL 页面、菜单、字体与 i18n |
| `components/asset_store/`、`gif_player/` | 素材目录（EEAS）与 bank 解码（EEGF） |
| `components/ble_ota/` | BLE GATT 传输协议层，不认识 flash 布局 |
| `components/acc_proto/` | 串口和 BLE 共用的外设协议库，纯 C。pogo 插拔由 `svc_accessory` 管理，已绑定设备的 BLE 输入会话由 `svc_link` 管理。 |
| `components/tinyrt_*` | TinyRT 运行时（子模块 `tinyrt/`）的 IDF 适配。`tinyrt_port` 私有依赖 `esp_wifi` 和 lwIP。轻应用自行提供配网界面，通过 `WIFI_CONFIG` 提供本次运行的凭据，通过 `NETWORK` 使用异步 HTTP(S)（流式上传和读取）、WebSocket 和 TCP/TLS/UDP 套接字（Level 9），Wi-Fi 在应用运行期间保持连接。Level 10 提供 16 kHz 单声道 Opus 编解码，轻应用可从麦克风采集、编码发送并解码播放。应用可选择将凭据写入自己的 `STORAGE` 存档，下次启动后读档并重新配置。 |
| `partitions/`、`sdkconfig.defaults*`、`sdkconfig.dev` | Flash 布局、芯片配置、开发固件配置 |
| `tools/` | 日常脚本（`tools/cli/`）及其实现、生成器、测试、仿真 |
| `tests/host/` | 产品级主机回归 |

## 架构

```
ui ───────┐                  app（采集任务）
  │       └──> app_bridge <──┘   ui 与 app 互不依赖，经 app_bridge 解耦
  ▼
svc（持有设置与业务状态，不依赖 LVGL）
  ▼
bsp_magie（稳定 API）── boards/<board>/board.h（引脚、器件）
  ▼
Kconfig 板型选择 · sdkconfig.defaults.<target> · partitions/*.csv
```

铁律：**bsp_magie 公共 API 之上的代码不知道芯片型号、PSRAM 大小或引脚号。** 依赖保持无环；新增依赖边前先确认画出的箭头图仍然无环。

### 分层职责

轻应用可通过 TinyRT Level 12 的 `input_events` 订阅边缘触摸，接收从屏幕左右边缘起手的完整触摸序列。未订阅时由宿主识别侧滑返回。应用菜单可调用 `app_exit()` 正常结束本次会话并返回大厅。

持有 `PEER` 权限的 Level 13 轻应用可用 `peer_open`/`peer_send`/`peer_recv` 与附近运行同一应用的吧唧直接收发（ESP-NOW，单包 ≤ 1400 字节），不需要路由器或服务器。射频由 `tinyrt_port/peer.c` 的后台任务启停：本次会话未配网时以不连 AP 的站点模式开在固定信道，使用随机本地管理 MAC；已用 `wifi_configure` 配网时挂在该站点上、跟随 AP 信道。包头带 `app_id` 哈希，应用只看到会话内对端编号。与 BLE 手柄由软件共存分时使用射频。实测工具见 `tools/dev/peer_bench`。

持有 `REMOTE_INPUT` 权限的前台轻应用可以调用 `link_open(1)`，让已绑定的手机或电脑连接吧唧。吧唧在窗口内作为 BLE 外设广播，由对端扫描。系统启动只登记输入回调。窗口在应用退出时关闭，等待认证连接最长 120 秒。OTA、图传、安装和配对各自使用原有窗口。

TinyRT 应用通过输入窗口、字段提示和读文本接口接收远程输入。扫描任意 BLE 设备、枚举或读写任意 GATT 特征，以及修改系统配对均由固件保留。Wi-Fi 输入模板使用 `WIFI_CONFIG` 配置当前会话的联网凭据，用 `NETWORK` 请求 HTTPS 并显示首次读取的正文字节数。在已绑定的电脑上，从 `esp32/` 运行 `python tools/dev/ble_input.py` 按提示输入。[输入服务协议](components/acc_proto/PROTOCOL.md)

Wi-Fi 驱动和 HTTP 客户端由 `tinyrt_port` 私有引用。`svc` 通过轻应用宿主回调接入。ESP-IDF 6.1 的 `esp_libc` 在启用 lwIP 时会统一导出系统 socket 头文件，因此其他组件的编译命令里也可能出现 lwIP 头文件路径。

`svc` 是一个 IDF 组件。组件外只使用 `include/`。`apps/` 负责 TinyRT 的运行、安装与应用状态，`audio/` 中的 `svc_audio_session` 仲裁共用的 codec，`svc_apps_audio` 和 `svc_apps_mic` 分别负责播放和采集。`transfer/` 仲裁 BLE 与 USB 的接收权，并把数据交给目标的写入接口。`system/` 管理设备服务，`devtools/` 放置调试与硬件测试代码。各模块的本地头随实现存放，仅跨模块使用的接口放在 `private/`。组件根的 `svc_eedb_frame.h` 供 SDK 对照调试协议。

| 层 | 可以调用的 BSP | 说明 |
|---|---|---|
| `main` | init 类（`bsp_display_start()` 等） | 只有它知道开机顺序 |
| `svc` | 设置 / 动作类（亮度、音量、关机） | 设置的唯一所有者：持有状态、写 NVS；getter 只读内存，不发 I2C |
| `app` | 读取类（`bsp_imu_read()`、`bsp_pmic_get_status()`） | 只搬运不持有，读完立即发布 |
| `ui` | 仅 `bsp_display_lock()` / `unlock()` | 其余一律经 `svc_*` 或 `app_bridge` |

判断归属的依据是**真值在谁手里**：在用户意图里、掉电要记住 → `svc`；在硬件里、每次都要重读 → `app`。系统设施（例如 RTC 已在 `bsp_rtc_init()` 里 `settimeofday()`）直接用标准库，不再包一层 svc。

禁止：UI 轮询会自己变化的 `svc` 数据（等于把 I2C 读搬进 LVGL 任务）；`app` 直接调 UI；任何层绕过 BSP 直接用 `i2c_master_*` / `gpio_*` / `i2s_*`（共享 I2C 句柄是 BSP 私有的）。

### 跨任务通信

LVGL 不是线程安全的。数据流向 UI 时按**谁决定时机**选择通道（都在 [app_bridge.h](components/app_bridge/include/app_bridge.h)）：

| 场景 | 通道 | 例子 |
|---|---|---|
| 生产者决定时机、离散状态刚变化 | 事件总线 `app_event_post()` | 充电插拔、按键手势、摇一摇、语言切换、素材目录变化 |
| 消费者决定时机、已有任务在持续读 | 最新值快照 `app_snapshot_*` | IMU 姿态（约 62 Hz）、电量百分比 |
| 消费者决定时机、没人在持续读 | 同步调用 `svc_*_get()` | `svc_power_battery_get()`（每次走 I2C，不可放进每帧回调） |

- 事件 handler 运行在 event loop 任务，访问 LVGL 前必须 `bsp_display_lock()`；`ui.c` 统一把事件映射为页面通知 `lv_lib_pm_notify()`。
- 电源键短按刷新显示活动计时；摇一摇已接入 TinyRT 应用的手势事件，系统 UI 仅记录日志，没有默认操作。
- 快照读的是内存（锁只保护结构体拷贝），可以每帧调用；首次采样前返回 `ESP_ERR_NOT_FOUND`，这是正常状态。
- 目前没有"每个中间值都必须送达"的数据流，所以没有 UI 队列。真出现这类数据（例如逐条日志）时再加，不预留空通道。
- 显示锁是递归锁：在 LVGL 回调里同步调用 svc、svc 内部再取显示锁不会死锁。

## 构建与烧录

环境：ESP-IDF 6.1（Windows 用 EIM 安装）。[tools/dev/idf.cmd](tools/dev/idf.cmd) 激活 EIM 环境、保持 UTF-8 控制台，再把参数交给 `idf.py`；EIM 不在默认位置时设置 `MAGIE_IDF_PROFILE`。

构建前将 RSA-3072 签名私钥放在 `esp32/secure_boot_signing_key.pem`。路径相对于 ESP-IDF 工程目录 `esp32/`，与构建目录无关。CI 从受保护的文件型机密注入同一路径。已有设备继续使用原私钥，独立开发板需要创建新签名链时，才在已激活的 ESP-IDF 环境中进入 `esp32/` 运行以下命令。

```powershell
python -m espsecure generate-signing-key --version 2 --scheme rsa3072 secure_boot_signing_key.pem
```

```powershell
cd esp32
# 首次配置客户版
tools\dev\idf.cmd -B build-s31-v2 -DIDF_TARGET=esp32s31 -DSDKCONFIG=build-s31-v2/sdkconfig build
# 首次配置开发版
tools\dev\idf.cmd -B build-s31-dev -DIDF_TARGET=esp32s31 -DSDKCONFIG=build-s31-dev/sdkconfig -DMAGIE_DEV=ON build
python tools/cli/flash_all.py --port COM11      # 增量构建 + 串口全烧录（不动素材、应用和配对）
python tools/cli/ota.py --transport ble          # 增量构建 + 通过已配对蓝牙升级
```

普通开发版和 HIL 版对选定组件使用体积优化和链接时优化。以上开发版命令生成带 EEDB 的签名 OTA 镜像 `build-s31-dev/magie.bin`，构建末尾会检查镜像能否放入 OTA 槽。

客户版采用 `sdkconfig.release` 关闭主副控制台、应用日志和 bootloader 日志。旧构建目录的 sdkconfig 优先于默认配置；首次构建客户版请使用新的构建目录和独立的 SDKCONFIG。ROM 上电输出独立于这份配置。

每次发布客户版固件，在仓库的 `output/Magie-v<版本>-S31-V2/` 同时交付两份服务器上传文件：含原厂素材的 16 MiB 出厂镜像 `Magie-v<版本>-S31-V2-factory-16MB.bin`，以及同次构建的签名升级镜像 `Magie-v<版本>-S31-V2-OTA.bin`。

**OTA 签名**。当前启用软件 OTA 验签，硬件 Secure Boot 关闭。ESP-IDF 使用正在运行的应用镜像签名块里的公钥验证新镜像。兼容的构建可以在任意机器上用同一把私钥签名。升级时发送签名后的 `magie.bin`。

**首次烧录与换钥**。新板或独立开发板换钥时，先用 `flash_all.py` 通过 USB 烧入并启动新密钥签名的应用。脚本按 `flasher_args.json` 写入引导程序、分区表、`otadata` 和应用，无需制作 16 MiB 整盘镜像。旧板更换分区布局前应先备份并检查数据边界。详见 [OTA 传输与排查](tools/docs/OTA_TRANSPORTS.md)。

**回滚**：`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` 与 `svc_ota_mark_valid()` 是一对。开机渐亮完成且面板写入成功后才确认本次启动。如果新镜像在确认前重启，bootloader 会尝试回退到可用镜像。

**LVGL 性能栏**：本机 `sdkconfig` 中关闭 `CONFIG_LV_USE_PERF_MONITOR` 后重新构建；只改 `sdkconfig.defaults` 不会覆盖已有 sdkconfig。

## Flash 分区

| 分区 | S31（[partitions_16mb_s31.csv](partitions/partitions_16mb_s31.csv)） | 作用 |
| --- | --- | --- |
| `nvs` / `otadata` / `phy_init` | 0x9000 / 0xD000 / 0xF000 | 设置与绑定 / OTA 槽选择 / PHY |
| `ota_0`、`ota_1` | 各 3.5 MiB | 双应用槽 |
| `storage` | 4.875 MiB | EEAS 素材目录 + EEGF bank（subtype 写着 spiffs，但不是文件系统）；best-fit 回收空洞，不自动整理碎片 |
| `coredump` | 128 KiB | 开发版在 panic 后保存 ELF 转储，可用同次构建的 ELF 解码 |
| `app_packages` | 3968 KiB | TinyRT 包库（`MAGIE_PACKAGE_BYTES` 必须与之一致） |
| `app_data` | 64 KiB | 应用私有 KV |

约束（理由写在 CSV 注释里，改之前先读）：`otadata` 必须正好 0x2000；app 分区 64 KiB 对齐且位于前 16 MiB；刻意没有 `factory` 分区；普通 OTA 只写备用槽和启动选择，**不能修改分区表**。增加字体、词条或图片前检查对应目标的签名镜像余量。

从旧版 5 MiB 素材布局升级前，先备份 Flash 并检查每个素材的结束位置。旧素材占用 `0xBEE000` 及后续区域时需要先搬移。

## 扩展指南

**新增外设**
1. `boards/<board>/board.h` 加引脚和 `BOARD_HAS_<PART>`。
2. `bsp_<part>.c` + `include/bsp_<part>.h`：挂在 `bsp_priv_i2c_bus()` 上；器件未装配时返回 `ESP_ERR_NOT_SUPPORTED` 而不是编译失败。头文件不暴露引脚、地址或第三方驱动类型，并加入汇总头 `bsp_magie.h`。
3. 按上面的分层决定上层接法：设置类加 `svc` API，数据类加 `app` 任务，系统设施什么都不加。

**新增板子**：新建 `boards/<新板>/board.h` → 在 [Kconfig](components/bsp_magie/Kconfig) 的板型 choice 加一项并 `select` 触摸驱动 → [board_select.h](components/bsp_magie/boards/board_select.h) 加分支 → 布局不同就加分区 CSV。CMake 需要据此选择驱动组件的能力用 Kconfig（如 `MAGIE_TOUCH_CST820`），其余器件开关用 `board.h` 的 `BOARD_HAS_*`。

**新增芯片**：`set-target <chip>` 并加 `sdkconfig.defaults.<chip>`（PSRAM / cache / flash）。

**新增页面**：菜单子界面实现 `ui_menu_view_t` 并用 MenuHost 的 push/pop；全局页面实现 `lv_lib_pm_page_t`、在 `ui.c` 注册、加入 `components/ui/CMakeLists.txt`。规范见 [UI README](components/ui/README.md)。`destroy()` 只清自己的指针和 timer，不碰控件、不推迟到动画之后——旧 screen 由 LVGL 在动画结束时释放，推迟会写野指针。

**新增业务任务**：`components/app/tasks/task_<foo>.c`，用事件总线或快照与 UI 通信，在 `app_start()` 中启动并加入 CMake 源列表。

## 约定

- **命名**：`bsp_*` 板级 API；`svc_*` 服务；`app_*` / `task_*` 业务层；`ui_page_*` / `ui_menu_*` 页面；`lv_lib_*` 自研 LVGL 工具库（不用裸 `lv_`，避免误认作官方 API）。
- **不写预留代码**：没有调用方的接口、开关和通道不进主线；需要时再加，删掉的东西查 Git 历史。
- **开发选项**：EEDB USB 调试桥（`CONFIG_MAGIE_EEDB`）只编进开发固件，见 [tools/docs/EEDB.md](tools/docs/EEDB.md)；`CONFIG_TINYRT_PERFORMANCE`（性能计数）默认关闭。产品构建两者都不含。
- **文档**：说明当前行为与约束，不写过程记录。计划、实验与验收报告放本地 `docs/superpowers/`、`docs/plans/`、`docs/reports/`（已忽略），结论落到代码注释或本文档。
- **i18n**：唯一数据源是 [strings.csv](components/ui/i18n/strings.csv)，构建时生成 `common/lv_i18n.h/.c`（不提交）；改词条后 18/24/28/36/48 五个字号的 CJK 字体子集须同批重新生成，步骤见 [tools/codegen/generate_ui_fonts.ps1](tools/codegen/generate_ui_fonts.ps1)。
- **测试**：改 UI / 服务后运行 `tests\host\run.cmd`；Python 工具测试 `python -X utf8 -m unittest discover -s tools/tests -p "test_*.py"`。主机测试通过不代表板上验证完成。

## 写给二次开发者的

- 尽量只利用 tinyRT SDK 增加你自己的子应用就行！不要随便动固件根仓库的内容！改了别人就可能安装不上去子应用了！
- 个人二开者，个性化的东西不要提固件仓的PR！例如乱七八糟的 UI！或者什么奇怪功能，如果想要别人用上你的东西，发布子应用 .trpkg 别人安装就行！
- 固件仓库只接收 Bug 修复的PR。
- 提PR一个个提，不要所有 fix 都耦合在一块儿，虽然有AI审核，但是仍然会增加验证的麻烦程度！
- 如果真的真的想要给固件仓库增加功能 feature，需要与仓库管理员沟通！

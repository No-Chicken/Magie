# Magie 固件（ESP32-S31 V2）

Magie 在 ESP32-S31 V2 上运行 ESP-IDF 和 LVGL，驱动 466×466 圆屏。图片、GIF、菜单和应用大厅都由固件绘制。独立安装的 `.trpkg` 轻应用由 TinyRT / WAMR 运行，设备只执行兼容的 AOT 包。

**读代码从 [`app_main()`](main/main.c) 开始。** [`components/app/`](components/app/) 采集电池、运动和按键数据。要查轻应用的安装、启动和退出，看 [`components/svc/apps/`](components/svc/apps/)。要改菜单或页面，看 [`components/ui/`](components/ui/)。首次构建先[准备源码](../docs/README.md#准备固件源码)，再按[构建与烧录](#构建与烧录)配置工程。

版本见固件 [`VERSION`](VERSION)、运行时 [`tinyrt/VERSION`](tinyrt/VERSION)、SDK [`tinyrt-sdk/VERSION`](tinyrt-sdk/VERSION) 和 [`dependencies.lock`](dependencies.lock)。发布记录见 [CHANGELOG.md](CHANGELOG.md)。

## 文档地图

| 想做什么 | 看哪里 |
|---|---|
| 构建、烧录、OTA、传素材、装应用的命令 | [tools/README.md](tools/README.md) |
| 设备操作（手势、按键、菜单） | [docs/user-guide.md](docs/user-guide.md) |
| 板子引脚与硬件验证状态 | [docs/boards/s31-v2.md](docs/boards/s31-v2.md) |
| UI 层 API、页面规范与硬性限制 | [components/ui/README.md](components/ui/README.md) |
| BLE 传输协议 | [components/ble_ota/BLE_PROTOCOL.md](components/ble_ota/BLE_PROTOCOL.md) |
| pogo UART、USB 数据线或 BLE 输入 | [acc_proto 协议](components/acc_proto/PROTOCOL.md)、[Wi-Fi 输入模板](tinyrt-sdk/templates/wifi_input/README.md) |
| USB 调试桥 EEDB（开发固件，点屏、按键、截屏、控件树，给 AI / 自动化测试用） | [tools/docs/EEDB.md](tools/docs/EEDB.md) |
| 素材目录 / bank 格式 | [components/asset_store/README.md](components/asset_store/README.md)、[components/gif_player/README.md](components/gif_player/README.md) |
| 应用大厅、应用安装 | [tools/docs/APPS_TESTING.md](tools/docs/APPS_TESTING.md)；AOT profile 与构建变量见 [components/svc/TINYRT_PROFILE.md](components/svc/TINYRT_PROFILE.md) |
| BLE / USB 双通道与容量 | [tools/docs/OTA_TRANSPORTS.md](tools/docs/OTA_TRANSPORTS.md) |
| 主机测试 / Windows 仿真 | [tests/host/README.md](tests/host/README.md)、[tools/simulator/README.md](tools/simulator/README.md) |

## 架构

看一个功能时，先沿着数据流找入口。箭头表示数据经过的模块。

```text
按键、电池、IMU  →  bsp_magie  →  app  →  app_bridge  →  ui
亮度设置         →  ui  →  svc_settings  →  显示驱动和 NVS
轻应用画面       →  TinyRT  →  svc/apps  →  app_frame  →  ui
传入文件         →  BLE 或 USB  →  svc_transfer  →  固件槽、素材目录或应用包库
```

### 启动顺序

[`main/main.c`](main/main.c) 负责安排初始化顺序。排查开机问题时，先看故障出现在下面哪一步。

1. 记录复位原因，初始化振动和显示。`bsp_display_start()` 启动面板、触摸与 LVGL，失败时 `app_main()` 提前返回。
2. `asset_store_init()` 读取素材目录，`app_bridge_init()` 建立事件循环和快照锁，再初始化电源管理。目录为空时，页面可以显示占位内容。
3. `svc_init()` 从 NVS 恢复设置并初始化时间服务。`svc_power_init()` 应用充电和电池保护策略。
4. `svc_apps_init()` 按屏幕尺寸启动 TinyRT 工作线程。开发版先启动 EEDB 接管 USB 读取，随后两种固件都初始化 USB、BLE 和 pogo 输入服务。
5. 持显示锁调用 [`ui_init()`](components/ui/ui.c)，注册页面、定时器和事件处理器，进入开机页。最后 [`app_start()`](components/app/app.c) 启动 PMIC 和 IMU 任务，并注册按键回调。

例如，开机时要恢复上次浏览的图片，[`svc_settings.c`](components/svc/system/svc_settings.c) 先从 NVS 取出图片编号。[首页](components/ui/pages/home/ui_page_home.c) 用该编号到当前目录找图，再由 [`ui_wallpaper.c`](components/ui/common/ui_wallpaper.c) 解码。删图后编号可能对应另一张图。

### 目录结构

`app` 和 `ui` 互不依赖，两者都能使用 `svc` 和 `app_bridge`。采集任务会向 `svc` 查询低电量阈值、低功耗模式和轻应用要求的采样率。

| 路径 | 主要职责 |
|---|---|
| [`main/`](main/) | 编排开机顺序 |
| [`components/bsp_magie/`](components/bsp_magie/) | 显示、触摸、音频、按键、传感器和应用存储等板级接口。[`board.h`](components/bsp_magie/boards/magie_s31_v2/board.h) 定义引脚和装配器件 |
| [`components/app/`](components/app/) | PMIC 与 IMU 采样、摇动检测、按键事件转换 |
| [`components/app_bridge/`](components/app_bridge/) | 事件、最新采样、轻应用帧和字体的跨任务传递 |
| [`components/ui/`](components/ui/) | LVGL 页面、菜单、输入处理、字体和翻译 |
| [`components/svc/`](components/svc/) | 管理产品状态和业务流程。`system/` 管设置、时间、电源和外设输入，`transfer/` 管接收和升级，`apps/` 管轻应用，`audio/` 协调播放和采集，`devtools/` 放调试和硬件测试代码 |
| [`components/asset_store/`](components/asset_store/)、[`components/gif_player/`](components/gif_player/) | 前者管理素材目录和空闲空间，后者按目录给出的偏移解码图片或动画 |
| [`components/ble_ota/`](components/ble_ota/)、[`components/acc_proto/`](components/acc_proto/) | 前者提供 BLE GATT、绑定和传输，后者定义 pogo、USB 和 BLE 共用的手柄与文本报文 |
| [`components/tinyrt_core/`](components/tinyrt_core/)、[`components/tinyrt_wamr/`](components/tinyrt_wamr/)、[`components/tinyrt_port/`](components/tinyrt_port/) | 分别接入包库和应用管理、WAMR 执行与绘图、设备存储和联网等平台能力。运行时源码在 `tinyrt/` 子模块 |
| `partitions/`、`sdkconfig.defaults*`、`sdkconfig.release`、`sdkconfig.dev` | Flash 布局、通用和芯片默认值、正式版与开发版配置 |
| [`tools/`](tools/README.md)、[`tests/host/`](tests/host/README.md) | 命令行工具、生成器、仿真与主机回归 |

### 分层职责

- **板级细节留在 BSP。** 上层只使用公开的 `bsp_*` 接口，不直接操作 GPIO、I²C 或 I²S。新增驱动时把芯片型号、引脚和总线句柄留在板级实现内。
- **设置由 `svc` 管理。** 例如 UI 调用亮度接口，服务负责写面板、维护当前值和保存到 NVS。`svc_time` 负责 RTC 初始化和校时。`svc` 对外公开 `include/`，模块间内部接口放 `private/`，业务逻辑不操作 LVGL。
- **持续采样由 `app` 负责。** 任务读硬件，页面读快照。普通页面只需使用 BSP 显示锁。轻应用的画面直出另有专用显示接口，见下文。

### 跨任务通信

[`app_bridge.h`](components/app_bridge/include/app_bridge.h) 定义事件与快照。一块电池就会用到几种不同的读取方式。

| 页面需要什么 | 代码怎么传 |
|---|---|
| 立即知道充电器插拔 | [`task_pmic.c`](components/app/tasks/task_pmic.c) 用 `app_event_post()` 发送 `APP_EVT_CHARGING_CHANGED`。`ui.c` 先复制状态，再由 LVGL 定时器更新页面 |
| 显示当前电量 | 采集任务用最新读数覆盖旧快照，`ui_poll_timer()` 调用 `app_snapshot_battery_get()` 读内存。运动数据同样走 `app_snapshot_motion_get()` |
| 查看电池详细状态 | `svc_power_battery_get()` 同步读取 PMIC，适合按需查询，避免放进每帧回调 |
| 显示轻应用新画面 | [`app_frame.c`](components/app_bridge/app_frame.c) 保存帧。`APP_EVT_APP_FRAME_READY` 只唤醒绘制定时器，多次通知可合并 |

`esp_event` 回调运行在事件循环任务中，访问 LVGL 前要取 `bsp_display_lock()`，结束时解锁。显示锁可以递归获取。`ui.c` 把语言、设置和素材变化转为 `lv_lib_pm_notify()`。用户键经 `lv_async_call()` 转到 LVGL 任务处理，切屏期间会忽略按键。电源键短按刷新活动计时，摇动可以传给轻应用。

快照锁只保护数据拷贝。首次采样前读取会返回 `ESP_ERR_NOT_FOUND`，超时返回 `ESP_ERR_TIMEOUT`，页面可沿用上一次读数。

### 轻应用、外部输入和联网

[`svc_apps_session.c`](components/svc/apps/svc_apps_session.c) 发布运行时生成的帧。[`ui_page_apps.c`](components/ui/pages/apps/ui_page_apps.c) 按会话和序号借用帧，绘制完成后归还。符合条件的帧由 [`ui_app_present.c`](components/ui/pages/apps/ui_app_present.c) 通过 `bsp_display_direct_*` 分条送屏。出现系统弹窗或录音指示等覆盖内容时，画面回到 LVGL 合成。

- **触摸与退出**　默认从左右边缘向内滑返回大厅。从 API Level 12 起，应用可以用 `input_events` 订阅边缘触摸，接管整段手势，再用 `app_exit()` 主动返回大厅。
- **实体按键**　KEY1 订阅后上报按下和松开，长按仍可退出应用。从 API Level 14 起，具备 INPUT 权限的应用可独立订阅 [POWER 单击和双击](tinyrt-sdk/docs/guides/input.md)。系统在松开时立即刷新活动计时，应用等待 300 ms 区分单击和双击。按住满 1 秒不计为点击，开关机仍由硬件处理。
- **外部输入**　`svc_accessory`、`svc_usb_input` 和 `svc_link` 分别管理 pogo UART、USB 数据线和 BLE。前台应用声明 `REMOTE_INPUT` 后可接收文本。有线输入无需蓝牙配对。BLE 表单用 `link_open(1)` 打开窗口，等待已绑定客户端认证最多 120 秒。焦点式输入可自动开窗，已握手的 USB 编辑端支持 FOCUS 时例外。见[外设协议](components/acc_proto/PROTOCOL.md)。
- **联网与音频**　应用通过 `WIFI_CONFIG` 提供本次会话的凭据，按需用 `NETWORK` 发起 HTTP(S)、WebSocket 或 TCP/TLS/UDP 通信。连接由 [`net_session.c`](components/tinyrt_port/net_session.c) 按需启动和复用，退出或更换凭据时清理。应用可用自己的 `STORAGE` 存档记住凭据。`svc_audio_session` 协调共用的音频设备，`tinyrt_port` 提供 16 kHz 单声道 Opus 编解码。
- **附近设备直连**　从 API Level 13 起，声明 `PEER` 的应用可用 `peer_open`、`peer_send` 和 `peer_recv` 通过 ESP-NOW 与附近运行同一应用的设备收发数据，每包最多 1400 字节。未配网时使用随机本地 MAC 和指定信道，已配网时跟随接入点信道。见 [`peer.c`](components/tinyrt_port/peer.c) 和[联调应用](tools/dev/peer_bench/)。

### 固件、素材和应用包怎么传

正式版和开发版都能通过 BLE 或 USB 接收这三类数据。[`svc_transfer.c`](components/svc/transfer/svc_transfer.c) 协调两条通道，同一时间只让一条通道写入。设备打开的接收页决定可以传什么。

| 设备入口 | 处理代码 | 写到哪里 |
|---|---|---|
| 固件升级 | [`svc_ota.c`](components/svc/transfer/svc_ota.c) | 备用 OTA 槽，验签通过后更新启动选择 |
| 图片传输 | [`svc_assets.c`](components/svc/transfer/svc_assets.c) | `storage`，先写完 EEGF 素材，再提交 EEAS 目录并通知页面 |
| 应用大厅 → 添加应用 | [`svc_apps_receive.c`](components/svc/apps/svc_apps_receive.c) 和 [`svc_apps_install.c`](components/svc/apps/svc_apps_install.c) | `app_packages`。轻应用的私有存档单独放在 `app_data` |

停在应用大厅时，已配对的客户端发起安装或卸载需经设备确认。主动打开「添加应用」后，安装和 BLE 卸载会直接执行。详见[应用安装与管理](tools/docs/APPS_TESTING.md)。

USB 共用 [EEOT 帧](components/svc/transfer/svc_ota_wire.h)。前台应用的有线输入走 ACC 消息。EEDB 是开发版额外提供的调试桥。

## 构建与烧录

### 首次构建

先按[源码准备说明](../docs/README.md#准备固件源码)取出两个子模块和 WAMR。以下命令都在 `esp32/` 目录运行。Windows 使用 ESP-IDF 6.1 和 EIM，[`tools/dev/idf.cmd`](tools/dev/idf.cmd) 会激活环境并以 UTF-8 运行 `idf.py`。安装位置不同可用 `MAGIE_IDF_PROFILE` 指定 EIM 的激活脚本。

签名私钥放在 `esp32/secure_boot_signing_key.pem`，不要提交到仓库。为已有设备做 OTA 需要沿用它信任的签名密钥。仅在为独立开发板建立新签名链时，在已激活的 ESP-IDF 环境中生成 RSA-3072 私钥。

```powershell
python -m espsecure generate-signing-key --version 2 --scheme rsa3072 secure_boot_signing_key.pem
```

按需要选择一个构建目录。已有的 `sdkconfig` 优先于默认配置，正式版和开发版各自使用独立的配置文件。

```powershell
# 正式版
.\tools\dev\idf.cmd -B build-s31-v2 -DIDF_TARGET=esp32s31 -DSDKCONFIG=build-s31-v2/sdkconfig build
# 开发版
.\tools\dev\idf.cmd -B build-s31-dev -DIDF_TARGET=esp32s31 -DSDKCONFIG=build-s31-dev/sdkconfig -DMAGIE_DEV=ON build
```

| 构建 | 配置及诊断方式 |
|---|---|
| 正式版 `build-s31-v2/` | [`sdkconfig.release`](sdkconfig.release) 关闭主副控制台、应用日志、bootloader 日志和崩溃转储，panic 后静默重启。ROM 上电输出独立于这份配置 |
| 开发版 `build-s31-dev/` | [`sdkconfig.dev`](sdkconfig.dev) 启用 [EEDB](tools/docs/EEDB.md) 和 Flash 崩溃转储。保留同次构建的 `magie.elf` 用于解码 |

开发版和 HIL 版会对选定组件做体积优化和链接时优化。构建末尾检查签名镜像 `magie.bin` 能否放进 OTA 槽。调整 LVGL 性能栏时，修改对应构建目录的 `sdkconfig` 中的 `CONFIG_LV_USE_PERF_MONITOR` 后重新构建。

### 烧录与升级

以下命令会写入设备，按场景选一条。示例使用正式版，开发版另加 `--dev`。串口号按实际设备替换。

```powershell
# 首次烧录，写入构建目录中 flasher_args.json 列出的区域
python tools/cli/flash_all.py --port COM11
# 已有同布局设备，打开「固件升级」后选择 USB 或已配对的 BLE
python tools/cli/ota.py --transport usb --port COM11
python tools/cli/ota.py --transport ble
```

每次发布客户版固件，在仓库的 `output/Magie-v<版本>-S31-V2/` 同时交付两份服务器上传文件：含原厂素材的 16 MiB 出厂镜像 `Magie-v<版本>-S31-V2-factory-16MB.bin`，以及同次构建的签名升级镜像 `Magie-v<版本>-S31-V2-OTA.bin`。

**OTA 签名**　当前启用软件 OTA 验签，硬件 Secure Boot 关闭。ESP-IDF 使用正在运行的应用镜像签名块里的公钥验证新镜像。兼容的构建可以在任意机器上用同一把私钥签名。升级时发送签名后的 `magie.bin`。

**首次烧录与换钥**　新板或独立开发板换钥时，先用 `flash_all.py` 通过 USB 烧入并启动新密钥签名的应用。脚本按 `flasher_args.json` 写入引导程序、分区表、`otadata` 和应用，无需制作 16 MiB 整盘镜像。旧板更换分区布局前应先备份并检查数据边界。详见 [OTA 传输与排查](tools/docs/OTA_TRANSPORTS.md)。

**回滚**　工程启用 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`。开机渐亮完成且面板写入成功后，[设置服务](components/svc/system/svc_settings.c) 才调用 `svc_ota_mark_valid()` 确认本次启动。如果新镜像在确认前重启，bootloader 会尝试回退到可用镜像。

## Flash 分区

当前 S31 V2 的 16 MiB 布局见[分区表](partitions/partitions_16mb_s31.csv)。[`bsp_app_storage_init()`](components/bsp_magie/bsp_app_storage.c) 会核对物理容量、可用容量和每个分区的类型、地址与大小。只改 CSV 会导致轻应用存储初始化失败。

| 分区 | 起始地址 | 大小 | 用途 |
|---|---|---|---|
| `nvs` | `0x9000` | 16 KiB | 系统设置与蓝牙绑定 |
| `otadata` | `0xD000` | 8 KiB | OTA 启动选择 |
| `phy_init` | `0xF000` | 4 KiB | PHY |
| `ota_0`、`ota_1` | `0x10000`、`0x390000` | 各 3.5 MiB | 两个固件槽 |
| `storage` | `0x710000` | 4.875 MiB | EEAS 素材目录和 EEGF 数据。按裸分区读写，不挂载 SPIFFS |
| `coredump` | `0xBF0000` | 128 KiB | 开发版崩溃转储 |
| `app_packages` | `0xC10000` | 3968 KiB | TinyRT 包库，大小须与 `MAGIE_PACKAGE_BYTES` 一致 |
| `app_data` | `0xFF0000` | 64 KiB | 应用私有 KV |

**普通 OTA 只更新备用固件槽和启动选择，无法修改分区表。** 两个固件槽按 64 KiB 对齐，`otadata` 占 `0x2000` 字节。整机出厂镜像覆盖整片 Flash，分区表中没有单独的 `factory` 槽。

从旧版 5 MiB 素材布局迁移前，先备份 Flash 并核对每个素材的结束地址。新布局把 `0xBEE000` 起的 8 KiB 留给[素材目录日志](components/asset_store/README.md)，紧接着是 `coredump`。旧素材占用这些区域时需要先搬移。

## 扩展指南

**新增外设**　在 `components/bsp_magie/boards/<board>/board.h` 定义引脚和 `BOARD_HAS_<PART>`。将驱动源文件列入 BSP 的 CMake 配置，在 `include/bsp_<part>.h` 暴露设备操作，并更新汇总头 `bsp_magie.h`。I²C 设备共用 `bsp_priv_i2c_bus()`。未装配的器件返回 `ESP_ERR_NOT_SUPPORTED`。上层设置和动作接入 `svc`，持续采样放在 `app`。

**移植板型或芯片**　当前 [Kconfig](components/bsp_magie/Kconfig) 和 [board_select.h](components/bsp_magie/boards/board_select.h) 只支持 S31 V2。新增板型需要添加板级定义和选择逻辑，并核对驱动依赖、芯片默认配置和分区校验。更换芯片还要核对 [TinyRT 的 AOT 目标与工具链](components/svc/TINYRT_PROFILE.md) 以及 [CLI 的目标表](tools/cli/_common.py)。

**新增页面**：菜单子界面实现 `ui_menu_view_t` 并用 MenuHost 的 push/pop；全局页面实现 `lv_lib_pm_page_t`、在 `ui.c` 注册、加入 `components/ui/CMakeLists.txt`。规范见 [UI README](components/ui/README.md)。`destroy()` 只清自己的指针和 timer，不碰控件、不推迟到动画之后——旧 screen 由 LVGL 在动画结束时释放，推迟会写野指针。

**新增业务任务**：`components/app/tasks/task_<foo>.c`，用事件总线或快照与 UI 通信，在 `app_start()` 中启动并加入 CMake 源列表。

## 约定

- **命名**：`bsp_*` 板级 API；`svc_*` 服务；`app_*` / `task_*` 业务层；`ui_page_*` / `ui_menu_*` 页面；`lv_lib_*` 自研 LVGL 工具库（不用裸 `lv_`，避免误认作官方 API）。
- **不写预留代码**：没有调用方的接口、开关和通道不进主线；需要时再加，删掉的东西查 Git 历史。
- **开发选项**：EEDB USB 调试桥（`CONFIG_MAGIE_EEDB`）只编进开发固件，见 [tools/docs/EEDB.md](tools/docs/EEDB.md)；`CONFIG_TINYRT_PERFORMANCE`（性能计数）默认关闭。产品构建两者都不含。
- **文档**：说明当前行为与约束，不写过程记录。将验证后的结论写进对应模块的文档或接口注释。
- **i18n**：唯一数据源是 [strings.csv](components/ui/i18n/strings.csv)，构建时生成 `common/lv_i18n.h/.c`（不提交）；改词条后 18/24/28/36/48 五个字号的 CJK 字体子集须同批重新生成，步骤见 [tools/codegen/generate_ui_fonts.ps1](tools/codegen/generate_ui_fonts.ps1)。
- **测试**：改 UI / 服务后运行 `tests\host\run.cmd`；Python 工具测试 `python -X utf8 -m unittest discover -s tools/tests -p "test_*.py"`。主机测试通过不代表板上验证完成。

## 写给二次开发者的

- 尽量只利用 tinyRT SDK 增加你自己的子应用就行！不要随便动固件根仓库的内容！改了别人就可能安装不上去子应用了！
- 个人二开者，个性化的东西不要提固件仓的PR！例如乱七八糟的 UI！或者什么奇怪功能，如果想要别人用上你的东西，发布子应用 .trpkg 别人安装就行！
- 固件仓库只接收 Bug 修复的PR。
- 提PR一个个提，不要所有 fix 都耦合在一块儿，虽然有AI审核，但是仍然会增加验证的麻烦程度！
- 如果真的真的想要给固件仓库增加功能 feature，需要与仓库管理员沟通！

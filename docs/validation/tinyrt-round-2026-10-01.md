# TinyRT 圆屏集成验收（2026-10-01）

本轮将两个子模块集成到主工程 `esp32/`，增加受限圆屏绘制接口和可选正常停止回调，更新番茄钟布局与退出保存。**主机测试、生产 LVGL 截图、固件构建、本轮设备的 30 项断言及远端递归克隆验证均已通过；设备原始内容恢复和读回核验已完成。** 前一轮设备结论保留在 [仓库拆分验收](tinyrt-2026-10-01.md)。

## 版本与目录

| 项目 | 已确认版本 / 状态 |
|---|---|
| 产品 | 本报告所在提交，分支 `codex/tinyrt-round`；两个子仓提交由同一提交的 gitlinks 固定 |
| TinyRT core | `4138e9ac56ed6b2408c5bc2bc103fd074477f756`，路径 `esp32/tinyrt` |
| TinyRT SDK | `6ecd29341ee996ea92e95f5add292bc0c006553e`，路径 `esp32/tinyrt-sdk`；契约已固定上述 core 并通过 `sync_contracts.py --check` |
| WAMR | `25bd7eb63e828e4bd242cc9b38d260b4b31c6605`（2.4.5） |
| ESP-IDF | `fff9895c82d744c7237be8847347bdd1b07c6643`（6.1） |
| 工具链 | Windows x64、MSVC 19.51、CMake 4.0.3、Ninja 1.12.1、Zig 0.13.0 |
| 番茄钟 | 正式 `demo.pomodoro` 与独立 TEST `demo.pomodoro.fast` 均为版本 3 |

SDK pin 包含权威 `guest-v1.h`、`abi-v1.json`、`wire-v1.json` 的 SHA-256，生成头与来源核对通过。WAMR 是按核心锁拉取的构建依赖；本机默认 `esp32/tinyrt/third_party/wamr` 已就绪。本轮固件构建显式使用同一固定 revision 的既有 WAMR 目录。

迁移前已备份主工程用户文件，逐项核对原文件及副本；用户 `.gitignore` 精确字节保留，原未跟踪试验和旧验收文档未移除。旧已发布 worktree 保留原版本。发布指引见 [主 README](../../README.md)。

## 新能力及主机验证

新增 `draw_round_rect`、`draw_arc`、`draw_text_box`，仍要求 DRAW 权限、仅 render 可绘制、首条 clear、最多 128 条命令及最多 63 字节 UTF-8。字号限制为 18/24/36/48。旧 ABI 1 guest 无停止导出仍可运行；新 guest 需要支持这些 imports 的核心版本，不能只凭 ABI 数字判断可用性。

可选 `tinyrt_stop()` 只对成功初始化且未失败的实例正常调用一次，受同一指令预算约束，停止期间禁止绘制。manager 仅在回调成功且 KV 变化时保存；失败、trap、超预算或保存失败均销毁实例，保留上次已提交状态。产品顶部返回及实体短按走宿主停止路径，不将返回触摸转交 guest。

| 验证 | 已确认结果 |
|---|---|
| Core 完整 CTest | 12/12；旧 runtime 865、新绘制/stop 346、manager 36、真实签名/store/WAMR 集成 220 检查；runner 8 个 Python 用例 |
| 独立边界探针 | 新绘制 imports 的 126 组真实 Wasm 数值边界通过，每次结束追踪内存为零 |
| SDK 工具及契约 | 45 项，44 通过、1 项因 Windows 符号链接权限跳过；硬链接保护执行通过；build/pack/validate 与来源检查通过 |
| SDK transport / package / NES oracle | 14/14、7/7、3/3 |
| 番茄钟生产 C | 正式 578、TEST 257、圆屏几何/触摸 552 检查，零失败 |
| 番茄钟实际 Wasm | WAMR 2/2，正式 3562、TEST 1805 检查，零失败；追踪内存峰值分别 96849 / 96840 B |
| 正常退出独立探针 | 运行 2469 ms 后停止，精确保存剩余 1497531 ms；重开暂停，暂停 tick 不递减，最终内存释放为零 |
| 产品路径与服务 | 路径 5/5；service 1/1、service_review 6/6、port 2/2、transport 2/2 |
| 产品 UI | 七个主机程序通过；真实圆角、完整/空圆弧、真实字体裁剪；宿主返回/实体键退出及 12 次重新进入 |
| 本机 Windows simulator | Release/x64 构建及 18 张标准页面截图完成；应用服务替身为空目录，不作为运行 guest 的证据 |

番茄钟前台 25m/5m，TEST 包明确显示 25s/5s。阶段结束只切换一次并暂停；坏状态回默认，重新打开总是暂停，使用 uint32 实际毫秒差并覆盖回绕。正常退出结算最后一段时差；运行每 60 秒保存检查点。故障或断电恢复范围仍取决于最近检查点，不承诺后台计时。

## 生产 LVGL 截图

四份帧来自生产番茄钟 Wasm 在真实 WAMR 中执行的输出，再由产品 `ui_app_draw.c`、实际字体和宿主返回按钮生成 466×466 圆形可视遮罩截图。这里是主机渲染结果，不是设备照片。

| 状态 | 内容 | PNG |
|---|---|---|
| 待开始 | 25:00，PAUSED，TAP START | [ready](../../esp32/tinyrt-sdk/examples/pomodoro/screenshots/ready.png) |
| 运行中 | 23:58，RUNNING | [running](../../esp32/tinyrt-sdk/examples/pomodoro/screenshots/running.png) |
| 工作完成 | 05:00，PAUSED，FOCUS DONE；休息需手动开始 | [break](../../esp32/tinyrt-sdk/examples/pomodoro/screenshots/break.png) |
| 退出后恢复 | 23:57，PAUSED；结算 63456 ms 后重开 | [restored](../../esp32/tinyrt-sdk/examples/pomodoro/screenshots/restored.png) |

复现入口见 [SDK 帧导出](../../esp32/tinyrt-sdk/tests/pomodoro/README.md) 和 [产品 UI 帧预览](../../esp32/tools/ui_tests/README.md)。二进制帧为当前匹配版本的 14340 B host C 结构测试夹具，不是稳定传输格式。真实屏幕裁切、手指操作、刷新性能尚需下节硬件记录确认。

## 固件构建产物

Windows 经本机 `esp32/build_utf8.bat` 完成 ESP-IDF 6.1 构建。使用构建目录中的 sdkconfig 副本，沿用已有正确签名配置；没有将本机配置、私钥或固件二进制纳入源码发布。

| 产物 | 值 |
|---|---|
| 文件 | 本机 `tmp/tinyrt-round-20261001/firmware/eebadge.bin` |
| 大小 | **2625536 B** |
| SHA-256 | `38041abe49d06dbea954b96c02a3d7f599f191eb98b9979e4d993d6bcf2dafb5` |
| 构建状态 | `Project build complete`；构建成功不代替刷入及板上验收 |

## 硬件测试与恢复

主任务负责人完成本轮设备试验，进程退出码 0，历时 **139.28 秒，30 项断言通过、0 失败**。证据为本机 `hardware/trial-summary.json` 和 `hardware/round-results.jsonl`。通过范围包括：

- 两个版本 3 包经实际 BLE 安装，正式包另验证重复安装识别。
- 正式番茄钟正常退出后保留 24:57，重新打开暂停；硬件重启后安装记录和状态保留。
- 四轮返回并重新打开；TEST 包完整 25 秒工作 / 5 秒休息切换及阶段完成提示。
- 两包卸载后应用数量为零。

连续串口记录只出现一次计划内重启；panic、watchdog、brownout 和 frame error 计数均为零。触摸坐标经测试控制台 `APP_TEST_TOUCH` 调用 `svc_apps_touch` 注入 guest；返回由 `APP_TEST_BACK` 经 `app_event_post` 进入系统按键事件路径。LVGL 顶部返回按钮另由主机 12 轮进入/退出测试覆盖。没有相机或真实手指验收；本报告的可视结果仍以上节生产 LVGL 主机截图为依据。

试验使用 COM12，并核对与先前识别的 USB / MAC 为同一设备；设备标识和 PIN 不公开。备份和恢复范围如下：

| 区域 | 操作范围 |
|---|---|
| 备用固件槽 ota1 | 备份起点 `0x310000`、长度 `0x300000`；测试固件只写该备用槽，结束后恢复并读回 |
| metadata / NVS | 备份起点 `0x8000`、长度 `0x7000`；恢复仅写 NVS 起点 `0x9000`、长度 `0x4000`，随后核对整份 metadata |
| 应用尾区 tail | 起点 `0xF10000`、长度 `0xF0000`；恢复并读回 |

恢复证据 `hardware/restoration.json` 确认 metadata、备用应用槽 ota1 和 tail 与试验前备份逐字节一致，且原固件正常启动。`trial-state.json` 已记录 `restoration_required=false`、`device_restored=true`。Windows 试验前未配对，清理返回 `UNPAIRED`，临时配对已移除。原始备份、读回文件及设备信息保存在本地忽略目录。

## 远端发布与新克隆

三个仓库均已推送。新目录从 GitHub 实际递归克隆产品分支，得到产品源码提交 `a49b7fa03884869eb3bc6a10fbb7f50715aaf4a8`，两个 gitlinks 分别精确指向上述 core / SDK 提交；本报告随后仅补充验证结果，源码和依赖不变。

新克隆中 `sync_contracts.py --check` 返回来源及固定版本均正确，产品路径测试 5/5 通过。直接用 SDK CLI 重新编译正式和 TEST 番茄钟，分别为 2364 B / 2355 B，SHA-256 与本轮真实 WAMR、生产 LVGL 截图和设备验收所用输入一致：

- 正式 Wasm：`40819386aebf519757312d0a867f1083e46a469c00fb09b4936c98a5af15997b`。
- TEST Wasm：`0d1113a3d1e9543528edc097b17c83446b5c627d29858bf5217de288903338ec`。

该新克隆及两个子仓状态均干净。本步骤确认远端依赖可获取与 SDK 构建复现，没有重复整机固件构建。原始记录为本机 `remote-*.log`、`remote-acceptance.md`。

## 保留的功能边界

FS 仍只有签名不可变包库和按应用 ID 隔离的 16×i32 KV，最多两个应用、单包最多 296 KiB。尚无资源读取、文件名/目录、字节文件读写、文件配额或通用文件管理器；原 `storage` 仍是 EEAS/EEGF 原始素材，不可作为通用文件系统格式化。

NES N1 是固定原创 ROM 的真实 CPU/PPU 诊断样例。新增核心对原无 stop 的 NES 二进制停止/重开主机兼容探针通过，但本轮没有交付游戏像素输出、音频、完整手柄、更多 mapper 或可玩帧率。前一轮每帧约 28.28 秒的设备观察仍属于历史证据。

Android/微信安装、长期稳定性、任意断电组合及真实硬件边界不由以上主机通过结果覆盖。本轮本地原始日志和备份位于忽略目录 `tmp/tinyrt-round-20261001/`；公开源码保留可复现测试入口及本报告，敏感设备数据不入库。

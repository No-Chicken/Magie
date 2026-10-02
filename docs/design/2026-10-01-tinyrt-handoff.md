# TinyRT 中间层实现交接与后续开发

初稿日期2026-10-01；当前契约更新至2026-10-02的0.1.0开发预览。Guest ABI、section包格式、可变区间store与BLE schema均为1；预发布期间旧内部格式不保留兼容，旧包和媒体需重建。AOT、缩放、包资源读取、KEY1与桌面预览已实现；通用私有FS、后台生命周期与音频仍未交付。factory/SDK/工具附件只在本地准备，人工游戏体验与本轮硬件验收完成后才合入main并发布v0.1.0。

## 1. 当前交付和仓库边界

| 仓库 | 职责 | 2026-10-01历史验证版本 |
|---|---|---|
| EEBadge，`codex/app-hall` | 板级适配、LVGL 宿主、BLE 接收窗口、存储分区检查、产品工具 | 本文所属提交；初始大厅功能为 `d9d7957` |
| `esp32/tinyrt`，Git submodule | portable C 包格式/验签、原子包库、应用管理器、WAMR 运行时与权威 ABI | 扩容与像素/调度 `9f8d949e4974b2fae0ca6bef74ad514b87f9ba01` |
| `esp32/tinyrt-sdk`，Git submodule | C guest 头、脚手架、编译/签名/验包工具、BLE 客户端和示例 | NES Maze 与查询 `5c424e2db62dabc51577501727815c0c41e8b47b` |

表内三个历史版本已推送各自远端分支，不能代替本轮未提交格式归一的源码组合；当前依赖以父仓最终submodule固定提交为准，尚未合入默认分支。`submodule` 是 Git 子模块，用来固定可复现的依赖提交。应用开发者一般只需要 SDK；产品开发者才需要 EEBadge 和 core。子模块修改应先在其仓库提交、推送，再在父仓库提交新的引用，不能只改父仓库路径里的文件。

已跑通：BLE 安装番茄钟 → 持久包目录 → 大厅启动 → 前台计时 → 正常退出保存 → 再次打开/重启恢复。包是独立 Wasm；番茄钟业务没有静态编入宿主。早期 N1 是 CPU/PPU 诊断样例；本轮另加可玩原创 NES Maze。交付与实际设备性能见 [开发者验收](../../esp32/tools/TINYRT_DEVELOPER_RELEASE.md)；手机、Wi-Fi、后台提醒尚未验收。

同日后续已加入可玩 Snake、信任范围、KV 合并、单包隔离与本地重新配对。Snake 实机游戏流程 43/43，最终固件配对/游戏 22/22，坏包卸载 18/18；单包损坏时另一应用仍运行，原包经 BLE 修复后最高分与重启身份保留。详见[MVP 加固验收](../validation/tinyrt-mvp-2026-10-01.md)。

实际板测用独立 `apps_push.py` 进程和 Windows BLE 传包，串口只负责自动导航和日志。主流程 69/69，增加 QUERY 恢复窗口后的最终固件定向验证 28/28。主机服务、UI、BLE 停止、Python 工具也通过对应测试。详见[验收记录](../validation/app-hall-2026-10-01.md)。不能把主机模拟器截图当实物照片，也没有人工手指触摸验收结论。

2026-10-01早期临时板测曾恢复原固件和数据；后续驻留镜像与本轮有限硬件验证状态以实际记录为准，不能把早期恢复结论当作设备当前状态。人工试用需部署当前分支宿主固件及匹配签名信任配置，旧内部包需重建。之后同一 ABI/能力内的子应用安装无需更新宿主。[人工安装流程](../../esp32/tools/APPS_TESTING.md)包含电脑准备、传包、配对、更新、卸载和故障处理。

## 2. 整体结构与数据流

```text
应用开发：C + app.json → SDK 编译为 Wasm → 固定wamrc开发AOT/签名.trpkg
                                                   │
电脑 apps_push.py → SDK BLE 协议 → BLE GATT 接收层   │
                              ↓                    │
                  svc_apps_receive / svc_apps ←────┘
                              ↓ 单一工作线程
                 TinyRT manager / package / store
                    ↙                       ↘
         Flash 包库 + NVS 存档            WAMR解释器/受信AOT
                                              ↓ 绘图命令快照
                                     app_bridge → LVGL 画布
                                              ↑
                                        触摸/时钟/订阅KEY1事件
```

- **core**：与 LVGL、ESP-IDF 解耦；WAMR 固定提交，使用经典解释器与指令计量。默认使用经典解释器；ESP32-S3可显式启用固定profile的受信AOT，保留bounds、原生栈与loop-poll取消检查。JIT、WASI、Guest线程/共享内存、SIMD等不开放。
- **产品服务**：[svc_apps.c](../../esp32/components/svc/svc_apps.c) 的一个工作线程串行拥有包库、NVS、WAMR。请求队列深度 8，复制请求载荷，超时后仍由引用计数保证请求活到处理结束。一次只运行一个 guest；安装/切换应用会先结束当前实例。
- **接收会话**：[svc_apps_receive.c](../../esp32/components/svc/svc_apps_receive.c) 管理 BLE 所有权和接收状态。开机不因 TinyRT 自动开启广播，用户点 `+` 才开启。应用窗口只注册 target 2，与固件/素材入口互斥。
- **板级**：[bsp_app_storage.c](../../esp32/components/bsp_eebadge/bsp_app_storage.c) 检查 Flash 几何和区域重叠；[tinyrt_port.c](../../esp32/components/tinyrt_port/tinyrt_port.c) 提供包库 IO 和隔离 NVS。
- **显示**：guest 仅提交有限绘图命令；`app_bridge` 复制帧，LVGL 任务取最新帧绘制。guest 不拿到 LVGL 对象或宿主指针，不能直接改页面导航。

未来 Wi-Fi 应复用验包、安装事务和应用管理器，在产品层补传输适配和认证，并维持串行所有权；目前还没有 Wi-Fi 实现，也不是加一个网络入口就完成产品验收。

## 3. 存储和安装事务

没有实现面向应用的通用文件系统。已实现的是自研不可变包库，以及使用 ESP-IDF NVS 的应用存档。

| 区域 | 当前布局/语义 |
|---|---|
| 包库 | Flash `0xB10000`，4992 KiB；两个 4 KiB 目录扇区 + 4984 KiB 可变包数据区 |
| 安装容量 | 最多 16 个应用，单包 2 MiB；按 4 KiB 对齐分配连续区间，更新需要额外完整新包的连续暂存空间；没有自动整理碎片 |
| 应用存档 | Flash `0xFF0000`，64 KiB 独立 NVS；按 app ID 隔离，每应用 16 个 `i32`，有效值总计 64 字节；不是每应用 64 KiB |
| 素材 | 原壁纸/GIF 素材库维持自己的管理逻辑，不与应用包混存 |

板级适配只接受当前已核对的 16 MiB 分区布局；要求八个显式分区，拒绝旧表，部署须按迁移方案更新分区表。不符合布局、区域冲突或当前不支持的加密标记会拒绝初始化，不自动格式化未知区域。NVS 也有已有页检查，不用“初始化失败就全擦”来掩盖问题。

一次安装按如下顺序进行：

1. 查询完整身份；相同包已安装则返回 `already-installed`。新应用先检查数量，更新检查版本必须增加。
2. 选足够连续的未占用区间，逐扇区擦除，再按序写入。每个 BLE 块 CRC 正确才交给安装器；传输中断/取消只丢弃此次未提交事务。
3. 完整接收后检查头、签名、payload SHA-256、整包身份和 Wasm 策略；校验不执行 guest。
4. 写另一目录扇区，先写目录主体并同步，最后写提交标记，再同步/读回恢复验证。目录使用代数、校验和及提交标记选择有效版本。
5. 客户端 QUERY 对照 app ID、版本、整包 SHA-256、包大小，才报告确定成功。FINISH 回复丢失时可以重连查询已持久提交的结果。

更新失败或未提交时仍使用旧目录；成功后同 ID 只有一个当前版本。目录恢复可选择仍有效的旧代，但这不是“新应用运行崩溃后自动回滚”：旧区间后续可复用，KV 也没有跟包一起做版本快照。

卸载先原子提交移除目录记录，再尽力清理对应 NVS；清理失败不撤回已经完成的卸载。新安装在接纳这个 ID 前必须再次成功清理，因此不会把遗留状态暴露给重装应用。包区间释放后下次使用才擦除；卸载不是即时安全擦除，应用区也未提供加密存储保证。

## 4. 包格式、重复安装和校验

完整格式见 [package.md](../../esp32/tinyrt-sdk/specs/package.md)，权威解析在 core 的 [package.c](../../esp32/tinyrt/runtime/package/package.c)。

```text
256字节固定头 | 16字节×section_count表 | 对齐后的Wasm/AOT/resources内容
```

头含`TRPKG001`魔数、format=1/ABI=1、section表定位字段、app ID、标题、应用版本、权限、内存页上限、每回调指令预算、签名 key ID、payload SHA-256 和 64 字节 ECDSA P-256 签名。数字采用小端，签名 r/s 采用规范大端；每项记录kind/flags=0/offset/size，按Wasm=1、AOT=2、resources=3严格递增；允许最小4字节零对齐，不允许额外间隙、尾随数据或非零保留区，不压缩。完整包上限2097152字节（2 MiB），含表、AOT元数据与资源。旧直接载荷布局不兼容。

app ID 为 1～31 字节 `[a-z0-9._-]`；标题为 1～63 字节严格 UTF-8。签名覆盖带域分隔符的前 192 字节头，头中的SHA-256覆盖从offset256开始的表、对齐、Wasm、AOT及资源；要求 low-S 规范签名。完整安装身份为 `(app_id, version, SHA256(整个包))`，查询还比对包大小。

| 场景 | 当前行为 |
|---|---|
| 同 ID、同版本、相同整包摘要/大小 | 返回已安装，不增加目录项、不重写包 |
| 同 ID、同版本、内容不同 | 拒绝冲突 |
| 同 ID、更低版本 | 拒绝降级；卸载后不保留版本高水位，不是硬件防回滚 |
| 同 ID、更高版本 | 独立空闲区间更新，提交后替换目录条目，保留该 ID 的 KV |
| 新 ID，已装 16 个应用，或连续空闲区不足 | 拒绝空间不足，不擦写已安装数据 |
| 未知签名 key ID、坏签名、摘要不匹配 | 拒绝，不提交为已安装应用 |
| 未知 ABI/权限、越界段、非法 Wasm 导入/导出 | 拒绝；不接受任意 native ELF/APK |

Wasm 必须使用支持的 `tinyrt` 导入、正确回调签名和显式有界内存；禁止隐式启动 section、自动构造器等入口。权限位 draw=1、input=2、storage=4、clock=8 会在导入/事件调用时检查。无任意文件、网络、GPIO 或原始 LVGL 访问权限。

BLE 先要求绑定所有者、加密、认证和 16 字节链路密钥。设备本地开启配对窗口后才显示六位配对码，已有绑定不自动接纳新设备。接收页现在支持本地二次确认“重新配对”，只清理 BLE 对端记录，保留设备 IRK、应用和存档；传输中拒绝恢复，无远程解绑指令。传输 CRC 处理差错，包签名另行验证。

每把受信公钥现在可限定 app ID 或末尾点命名空间；非重叠范围的两个发布者不能互相更新应用。空范围明确授予中央发行者全域权限，重叠范围允许指定钥之间换签。信任清单随宿主固件部署，可禁用单把钥；未实现在线钥更新和逐应用权限确认界面。公开开发钥需要显式 `TINYRT_ALLOW_DEVELOPMENT_KEY=ON`，默认拒绝。配置示例见[人工安装文档](../../esp32/tools/APPS_TESTING.md)。

APP_INFO只接受70字节schema1请求（u16=1+identity68）与248字节schema1回复，要求HELLO的PACKAGE_SECTIONS位64；旧68/164布局已移除。RUNTIME_INFO为136字节schema1，package_formats只报格式1位（1）；STORAGE为92字节schema1。含AOT的包必须由Host配置的RELEASE授权签署，或由显式开启的DEVELOPMENT授权签署且属于demo.后代；实际selected_backend与fallback_reason由设备返回，签名不能自行授予AOT权限。字段以[包协议](../../esp32/tinyrt/specs/package.md#ble-协商合同)为准。

恢复包库先选择最新结构有效目录，再逐包验证：坏包单独隔离，不回退整个目录。健康项继续使用，隔离项占用原有容量；`quarantine` 可诊断，原始签名包可修复，或 `uninstall --app-id` 读取完整身份再卸载。IO、内存、忙和宿主配置错误不当作坏包。启动中发现的新损坏也同步到大厅快照。

PC `apps_push.py` 只先做本地结构预检；SDK `validate` 验证信封/签名并明确返回 `wasm_validation: not_performed`。完整 Wasm 校验与运行测试仍是设备/core 的责任。ABI1已有`asset_read(offset,ptr,len)`，在init/event只读当前签名包resources，每次最多4096字节；这不是通用应用私有文件系统。SDK `validate`也不会执行或证明AOT安全。

## 5. 运行生命周期与内存

生命周期为 `未运行 → 校验/装载 → init → event + render → stop → destroy`。必需回调为 `tinyrt_init(width,height)`、`tinyrt_event(kind,x,y,arg)`、`tinyrt_render()`，可选 `tinyrt_stop()`；均返回 `i32`，0 表示成功。

- 默认约每 100 ms 发一次时钟事件，guest 可用 `clock_interval(1..1000)` 请求间隔，回调完成后再计时、不积压补帧，触摸默认release；init以mask56订阅press/move/release/cancel。KEY1事件6的x=1、y=1按下/0释放、arg=0，以mask64订阅，或mask120同时订阅触摸；CANCEL清按住状态，KEY长按保留Host返回。长任务自行分片并成功返回。没有后台多应用、线程、音频或suspend/resume。
- 只有 render 阶段允许绘制，每帧先 clear，或 draw_skip 保留当前画面；命令、文本与最多256×240 RGB565源图复制到宿主结构；`draw_rgb565_scaled`可让Host按floor最近邻缩放到画布内目标；不保留 guest 字符串指针。宿主拥有圆屏顶部返回按钮，应用不能覆盖或消费其触摸。
- 成功回调产生的 KV 变化先留在 RAM，普通保存尝试按 manager 全局五秒合并，跨实例及应用切换保留时钟；失败尝试也消耗周期。正常 stop 强制提交最后变化，是限频例外，不阻塞再次启动。回调异常、超预算、非法宿主调用或失败返回后立即废弃实例，不再调用故障实例的 stop，未保存 RAM 被丢弃。正常调度下断电窗口约五秒加调度延迟；存储故障时不承诺上界，也不承诺操作者频繁启停或重启下的物理写入硬上限。
- 正常 stop 在 init 成功后最多执行一次且同样限预算；无论 stop/保存是否成功都销毁实例。断电不保证 stop，所以重要状态需要应用主动检查点。
- UI 使用会话号与帧序号忽略旧实例的迟到事件。离开页面发停止请求；画布内存等退出动画结束、实际收到 `LV_EVENT_DELETE` 后再释放，避免动画读取已释放缓冲。

| 资源 | 限制或分配方式 |
|---|---|
| Wasm 线性内存 | 包声明 1～16 页，每页 64 KiB；上限 1 MiB。番茄钟声明 2 页，上限 128 KiB |
| 运行时受计量堆 | core 自定义 allocator 合计上限 2 MiB，含其分配的模块/实例、Wasm副本、线性内存、执行环境及保守AOT映射预留；调用方持有的输出frame另计；分配失败则返回错误 |
| C guest 栈 / 解释器栈 / 服务线程栈 | SDK 链接的 C 栈 16 KiB（在线性内存内）；执行环境栈设置 8 KiB；产品工作线程栈 24 KiB。三者不是同一块内存 |
| 绘图命令 | 每帧最多 128 条，每条文本最多 63 字节；含122880字节像素载荷；按当前`sizeof(tinyrt_frame_t)`分配，runtime/manager直接写调用方未发布frame；产品画面与队列buffer另计，跳帧不复制 |
| 屏幕画布 | 应用页单帧 RGB565 的像素净数据 466×466×2=434312 字节，约 424 KiB；实际还含 stride 对齐和 LVGL 元数据 |
| 显示刷新缓冲 | 当前 32 行双缓冲，净像素数据共 59648 字节；DMA/内部连续内存仍需额外余量 |
| BLE 暂存 | 32 KiB 块缓冲置于 PSRAM；请求复制另占内存，验签使用小块读取 |
| CPU 预算 | 每个 guest 回调 1～100000 条受计量指令；不是毫秒上限，也不覆盖所有宿主绘制/Flash 工作耗时 |

**2 MiB 不是整个应用功能占用整机内存的硬上限。** allocator 头开销、manager、工作线程/队列、桥接帧、LVGL、BLE、NVS 等在该限额之外。启动时 manager 先读一份 Wasm，runtime 又复制一份，前者随后释放，存在短暂双份开销；校验 Wasm 时也需整模块内存。主包哈希分块并不代表启动全过程零拷贝。

大块内存通过 ESP-IDF/LVGL 当前分配策略使用 PSRAM；桥接帧和 BLE 缓冲显式指定 PSRAM。core 的普通 malloc/calloc 不自行硬编码 ESP32 内存属性。当前 sdkconfig 允许 malloc 使用 PSRAM，但不能据此假定所有运行时分配都在 PSRAM；内部 SRAM 的栈、BLE 和连续 DMA 缓冲仍要单独测量峰值。

番茄钟是前台 25m/5m demo，正常退出保存，重开暂停。运行中每 60 秒写检查点，开始/暂停/重置/阶段切换也保存。强制掉电只能恢复最近提交点；正常调度下约损失最多 60 秒，若长时间未调度则可能更多。尚无后台闹钟、声音或振动。

## 6. UI 会话交接地图

宿主 UI 仍放在 EEBadge；番茄钟自己的布局放在 SDK 示例。可以另开 UI 工作，不需要修改包库、协议或运行时才能换大厅外观。

| 要改的内容 | 文件 / 逻辑 |
|---|---|
| 菜单名称与图标 | [ui_menu_model.c](../../esp32/components/ui/pages/menu/ui_menu_model.c) 保留 `UI_MENU_GAMES`/`UI_ICON_GAMES`；[strings.csv](../../esp32/components/ui/i18n/strings.csv) 将显示文案改为应用大厅 |
| 大厅卡片、左右选择、进度条、加号 | [ui_menu_apps.c](../../esp32/components/ui/pages/menu/views/ui_menu_apps.c)；旧导出名仍为 `ui_menu_games_view`，所以不要只搜索 apps 符号 |
| 接收/配对/进度/结果页 | [ui_page_app_install.c](../../esp32/components/ui/pages/apps/ui_page_app_install.c)，页面名 `app_install` |
| 启动后的宿主画布与顶部返回 | [ui_page_apps.c](../../esp32/components/ui/pages/apps/ui_page_apps.c)，`apps` 是全局大厅容器，`app` 是运行页 |
| guest 图形翻译为 LVGL | [ui_app_draw.c](../../esp32/components/ui/pages/apps/ui_app_draw.c) |
| 页面注册、全局导航、KEY | [ui.c](../../esp32/components/ui/ui.c)、[ui_input.c](../../esp32/components/ui/ui_input.c) |
| 番茄钟界面/业务 | [examples/pomodoro/main.c](../../esp32/tinyrt-sdk/examples/pomodoro/main.c)，改后重新编译签名，提高版本后安装 |

大厅每 200 ms 读服务目录快照，使用 app ID 保存选择；滑动约 42 px 换选择，点击调用 `svc_apps_launch()`，加号/空卡片打开接收页。删除按钮对选中完整身份弹出确认，明确同时清存档，异步 request_id 只处理对应结果，完成后选择相邻项。当前封面是按 ID 生成的颜色与字母，没有使用包内图片。

接收页每 150 ms 读状态；等包 120 秒、进度停滞 30 秒超时。成功至少显示 2.5 秒，并等待客户端 QUERY **同一完整身份**及实际断连才自动退出；未 QUERY 的已提交结果保留最多 120 秒用于重连确认。取消、KEY、超时均通过服务关闭接收窗口，关闭失败留在页面供重试；活跃接收过程不会被普通充电导航抢走。

UI 重做须保留：只在 LVGL 线程操作对象；通过服务发起安装/运行；状态来自服务快照；正常返回结束 guest；顶部逃生按钮始终可用；退出动画期间画布有效；接收窗口结束要释放其 BLE 所有权。不要把仅“传到 100%”画成安装成功。

466×466 圆形边缘不能放关键信息。改 CJK 文案时同批生成全部五个字号字体（18/24/28/36/48），并复查固件槽余量；生成 i18n C 文件不手改。当前开发套件固件构建大小 2,756,608 字节，3 MiB 槽剩 389,120 字节（约 12%）；它的板测状态单独记录。

Windows 仿真工程在本机 `C:/projects/program/lv_sim_win`，直接引用本仓库生产 UI；`build-eebadge.ps1 -Capture` 生成预览。硬件替身在 `esp32/tools/simulator`，见本机对应 README；部分仿真辅助文件被忽略，不能假设新 clone 已包含本机全部工具。仿真适合布局、字体和手势回归，不替代设备 BLE/Flash/内存验证。

## 7. 新子应用开发流程

从 SDK 根目录执行（以下路径为示例，替换为自己的路径）：

```powershell
python -m pip install -r requirements.txt
python -X utf8 tools/tinyrt.py new my-app --app-id demo.my-app --title "My App" --template game
python -X utf8 tools/tinyrt.py build my-app --cc path/to/zig.exe
python -X utf8 tools/tinyrt.py run my-app --runner path/to/tinyrt-run.exe --frames 0,330
python -X utf8 tools/tinyrt.py pack my-app --aot --development-key --wamrc path/to/wamrc.exe
python -X utf8 tools/tinyrt.py validate my-app/build/demo.my-app.trpkg --development-key
```

工具需要 Python 3.10+、支持 wasm32 的 Clang 或 Zig 0.13.0；SDK requirements提供cryptography与Pillow。设备须明确配置对应公钥/key ID；上述命令使用公开开发钥，不生成正式密钥，也不会自动给设备添加信任；AOT须有DEVELOPMENT授权和匹配profile。首次工具下载URL尚未发布，当前提供匹配本地runner/wamrc。桌面预览尊重Guest虚拟时钟，耗时不代表deviceFPS；全部函数与JSON脚本见[SDK AGENTS.md](../../esp32/tinyrt-sdk/AGENTS.md)。`--development-key --key-id 1` 仅适用于显式信任公开测试钥的试验设备。

具体流程：

1. 在 `app.json` 固定 app ID、标题、版本、权限、内存页和指令预算，编辑 C 源码。使用 SDK `include/tinyrt.h`，实现三个必需回调及必要的 stop；应用通常不依赖 ESP-IDF、宿主源码或 WAMR 构建。
2. 采用事件驱动，不能在回调中无限循环或阻塞等待；耗时工作自行分片。为 466 圆屏保留顶部宿主返回空间。KV 中自存数据结构版本，更新时识别/迁移旧值。
3. 编译、打包、验签，再用真实 core/Wasm 测试逻辑、资源上限、非法输入和保存失败；SDK 信封校验通过不代表应用运行正确。
4. 通过 `apps_push.py` 在已部署宿主上安装，人工验证进入/退出、正常保存、断电后检查点、更新和卸载重装。
5. 每次发布修改都递增应用版本，分发签名包；相同 ABI/导入能力内无需重编宿主。新增系统 API 则先改 core 契约/实现与宿主，再同步 SDK 固定快照，最后发布兼容应用。

第一方示例适合放 SDK 的 `examples/`；以后业务应用独立仓库并锁定 SDK 版本，避免每新增一个 app 就让 EEBadge 再加一个子模块。core 契约是单一来源；SDK `scripts/sync_contracts.py --core ... --check` 核对固定提交与摘要。发布顺序为 core → SDK → 产品引用。

## 8. 风险与下一阶段待办

本次复核未新增证据表明已验收的番茄钟安装路径存在阻断性故障；以下是明确的产品边界与后续事项，不表示已经完成生产安全认证。各项给出触发条件、影响和最小推进范围。

| 编号 / 等级 | 已知边界、触发与影响 | 最小推进范围 / 验证 |
|---|---|---|
| R1 / 量产配置仍待交付 | 已有多公钥清单、禁用配置、曲线与重复 ID 检查，公开开发钥默认拒绝，必须额外显式开启；试验仍使用公开测试钥 | 正式私钥由受控发布流程保管，部署正式信任配置并关闭测试控制台；轮换/吊销随宿主更新，在线信任服务未实现 |
| R2 / 本轮已加固 | 公钥约束精确 app ID 或末尾点命名空间，已用两个真实签名者测试跨域更新拒绝和明确重叠换钥；空域兼容中央发行者 | 多发行者发布必须分配不重叠范围；发布前审查全域授权与范围重叠，避免配置主动放宽隔离 |
| R3 / 本轮已加固 | 新增本地确认解绑/重新配对；删除对端记录，保留 LOCAL_IRK，不擦整库。停止失败、旧回调、持久化失败重试有测试 | 删除多个 BLE 记录类型不是整体原子事务；IDF 6.1 的 RAM 先删/NVS 后提交补刷适配需随 IDF 升级复核；手机平台互通仍待测 |
| R4 / 本轮已加固 | manager 普通保存按五秒合并，跨实例保留时钟，正常退出强制刷新，异常实例丢弃未提交 RAM；回绕、高频、保存失败已有回归 | 明确正常停止/重建/重启例外；仍需长期物理磨损与断电测试，不将软件节流声明为任意操作下的写盘硬上限 |
| R5 / MAJOR | 更新保留同 ID 存档，但无自动数据 schema 迁移、崩溃隔离清单或“试运行失败回滚包+存档”；签名/Wasm 合法但逻辑错误的高版本会替换旧版，普通安装又拒绝降级 | 先约定 app 数据版本，再实现健康状态/恢复策略；用 init 失败、预算超限及存档版本不兼容包验证 |
| R6 / 存储边界 | 已扩为 16 应用/单包 2 MiB/约 4.87 MiB 包数据；区间碎片可能导致总空闲足够却无法更新，旧库需备份后清空、重建当前包重装 | 查询最大连续区间、预留更新空间；通用私有文件API、自动整理仍未实现；资源已有asset_read |
| R7 / MINOR，尚待实机压力证据 | 已有恢复/失败注入测试和真实断连验证，但没有本轮随机断电及长时间循环安装/启动内存曲线；2 MiB 计量不覆盖整个系统 | 固定签名大包/边界 Wasm，统计内部 SRAM 最大连续块、PSRAM、各任务栈水位与总峰值；随机断电验收以目录/包/存档一致性为准 |
| R8 / 本轮已加固 | 最新结构有效目录优先，坏包单独隔离；健康包继续使用，旧应用不复活。提供诊断、同包修复和完整身份卸载；资源/配置错误不隔离 | 这是已安装包字节健康检查，不是对应用逻辑正确性的保证；已签名但崩溃的升级仍属于 R5 |
| R9 / MINOR | 权限是包内声明的有限 API 权限，无用户逐项授权、发布者展示；UTF-8 标题合法不代表固件子集字体有字形；大厅尚未从资源段解析应用图标 | 后续 UI 工作展示必要身份/权限/错误，配合资源 API 与字体回退能力，不把 UI 修饰当底层权限隔离 |
| R10 / MINOR | BLE 当前 20 字节默认分片、32 KiB CRC 块；无跨连接字节续传。大包断连需从头重传，PC Bleak 验收不能证明 Android/iOS/小程序兼容 | 先记录不同包长吞吐和断连恢复，再做手机 GATT/配对互通；续传需有持久事务身份与边界设计 |
| R11 / MINOR | 代码卸载是目录释放并尽力清 KV，不立即覆写所有旧字节；未加密区域不能承诺敏感存档保密 | 定义存档敏感度与设备转让清除策略，若启用 Flash/NVS 加密需先扩展并验证现有适配边界 |

运行时解释器、解析器和宿主都是设备 C 代码的一部分；Wasm 限制不等于操作系统级完全隔离，也不能用签名证明应用无逻辑问题。应逐步补 malformed 包/Wasm 模糊测试和依赖升级回归。当前只允许正数递增版本的规则也不是不可绕过的安全防回滚：卸载、新 app ID 或换库会改变其上下文。

容量、显式分区和离线迁移预检已实现；后续继续只读包资源 API、文件配额、试运行失败后的包/存档联合回滚与随机断电压力测试。原创 NES Maze 已使用新增像素/时钟接口，触摸生命周期与KEY1已实现；资源型nes-player只支持mapper0 NROM-128/256、8 KiB CHR-ROM，无trainer/NES2/four-screen或音频。本轮原创卷轴实机体验仍待人工验收。

## 9. RAM、Flash 与图形能力的区别

`TINYRT_RUNTIME_HEAP_LIMIT=2 MiB` 是运行时分配器的动态配额，不是开机预留的固定块，更不是可安装应用总大小。当前串行运行一个前台 guest；计量包括WAMR模块、实例、线性内存、执行栈、模块副本及AOT映射保守预留，经同一个分配器累计。它不包含调用方frame、LVGL画布、显示 DMA、业务队列、系统线程栈、NVS 和分配器头；实际物理分配可在达到配额前失败。单个 guest 清单还另有限制：最多 16 页，即 1 MiB 线性内存，不能把整个 2 MiB 都声明为线性内存。

本板物理 PSRAM 为 8 MiB，代码/只读数据启用 PSRAM 映射，显示与其它服务也共享 RAM。当前 `malloc` 由 IDF 按大小和能力分配：小块偏内部 SRAM，大块可进 PSRAM，不能承诺所有 TinyRT 内存都在 PSRAM。两个 466×32 RGB565 显示缓冲合计 59,648 字节；应用 LVGL 画布的像素数据为 434,312 字节（约 424 KiB），均须另计。内部连续块对 DMA 很重要，PSRAM 总量有剩余也不能替代它。

Snake 在主机真实 WAMR 的受计量分配峰值为 98,864 字节，约 96.5 KiB；因此当前轻量 demo 距离 2 MiB 配额很远。这是主机计量结果，不是整机物理峰值。NES 单张 256×240 RGB565 帧为 120 KiB、双缓冲 240 KiB；仅凭这个大小无法证明完整 NES 的 ROM、核心、音频、宿主开销与帧率满足要求。后续可做按设备 profile 调整 RAM 配额，先测 CPU、内部连续 SRAM、PSRAM 与系统总峰值，再决定是否放宽到更高值。

16 MiB Flash 的当前有效布局如下。BSP 要求八个显式分区并严格检查边界；旧设备必须通过串口进行已备份的布局迁移，普通 OTA 不会修改分区表。

| 区域 | 大小 | 用途与回收边界 |
|---|---:|---|
| `0x000000..0x00FFFF` | 64 KiB | bootloader/分区表保留、系统 NVS 16 KiB、OTA 元数据 8 KiB、PHY 4 KiB；不是普通应用可用空间 |
| `ota_0` `0x010000` | 3 MiB | 一份完整宿主固件槽 |
| `ota_1` `0x310000` | 3 MiB | 另一固件槽；为 OTA/回退保留，槽内剩余字节不能存子应用 |
| `storage` `0x610000` | 5 MiB | 原有 EEAS/EEGF 图库素材；SPIFFS subtype 只是标识，内容没有挂载成通用 FS |
| `app_packages` `0xB10000` | 4992 KiB | 目录 8 KiB + 可变数据 4984 KiB；16 项，单包 2 MiB，更新独立暂存 |
| `app_data` `0xFF0000` | 64 KiB | 所有子应用共享的隔离 NVS；每 app 当前最多 16 个 i32，有效值 64 字节，另有身份/元数据/日志开销 |

Flash 已按上述用途划定，素材区与包库不互相借用。本轮调整分区与`TRDIR001`/format1可变区间目录，将数量扩到16；更新所需连续暂存仍须预留。旧三槽库虽有相同magic/format数字，slot语义完全不兼容；core已删除旧解码器，不会自动格式化。迁移须备份、验证素材边界、导出旧包留档，再清空重建包库并安装当前SDK重建的包；旧 KV 的恢复顺序见迁移说明。RAM 上限与 Flash 容量是两个独立约束。

当前番茄钟、counter、color、Snake 都是 C 编译的 Wasm 应用；guest 不链接 LVGL。它们调用 TinyRT `draw_*`，宿主将有界绘图命令交给 LVGL。Snake 本身是游戏逻辑，并非一组 LVGL 控件。NES 的 CPU/PPU 在 guest 内运行；Maze 示例以可选 ABI 1 导入 `draw_rgb565` 输出完整帧，`draw_skip` 跳过未完成帧，`clock_interval` 请求时钟。像素尺寸、边界、权限和 guest 地址均检查后深复制；旧宿主会拒绝不认识的导入。当前可订阅完整触摸生命周期与KEY1按下/释放；没有音频API。

## 10. 网站应用上传与分发约定

以下为供网站会话实现的接口约定；本文没有核验或修改网站后端。设备当前唯一必需的安装文件是完整签名 `.trpkg`；`.pkg` 是同格式的另一扩展名，`.rtpkg` 不是当前工具输出。包内已有应用身份、整数版本、标题、ABI、权限、内存/指令预算、key ID、摘要、签名、Wasm、可选受信AOT和资源字节。无需再给设备传 `.wasm`、开发 `app.json`、ESP32 固件 `.bin` 或独立签名文件。

| 网站上传项 | 要求 | 消费者 |
|---|---|---|
| 签名 `.trpkg` | 必需；按原始字节保存，禁止修改包内标题或重新压缩内容 | 网站校验、下载器、设备验签安装 |
| 简介、详细说明、操作说明、分类、版本说明、开发者、许可/来源 | 商店必需字段；由网站表单/数据库保存，可提供独立 `catalog.json` 导入，但设备不要求此文件 | 网站及手机商店页面 |
| 方形 icon/封面、游戏截图 | 商店展示所需；支持圆形裁切安全区，可接收 PNG/WebP/JPEG 并由网站派生缩略图 | 网站/手机；当前设备大厅尚不能读取这些远端图片 |
| 演示视频或 GIF | 可选，适合展示实际玩法；注明模拟器预览或设备实拍 | 网站/手机 |
| 源码/仓库地址 | 可选；受采用代码或素材许可要求约束 | 开发者与审核流程 |

网站须从包解析并验签后生成 `app_id`、整数 `version`、`title`、`abi_version`、`permissions`、`memory_pages`、`budget`、`key_id`、整包 `sha256` 与 `size`，不能让上传者另一份 JSON 覆盖这些权威值。同 `(app_id, version)`、同摘要为幂等重复；不同摘要拒绝，修改内容必须增加版本。开发者身份与可发布 ID 范围由网站账户/受信公钥注册关系约束；新上传公钥不能自行成为设备信任根。

下载目录接口建议返回：稳定包 URL、整包 SHA-256、大小、上述已验签兼容性字段，以及展示资料。额外的 `version_name`、目标屏幕/板型、最低宿主版本和功能列表作为商店兼容性元数据；这些字段**当前不在包格式1的完整设备验证契约里**，不能宣称设备已据此检查。新增严格约束需同步升级包/宿主契约。私钥留在开发者或受控签名发布流程，上传接口不收私钥。

网站演示图与应用运行必需资源应分别管理。前者不参与安装；后者应封装进受签名的应用包，ABI1已有只读asset_read，供Guest在init/event分块读取resources；它不开放任意路径或私有文件写入。图片/ROM/后续音频资源继承包签名与版本更新的一致性，不能靠额外裸传文件绕开校验。

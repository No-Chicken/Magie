# 应用大厅与蓝牙安装

当前固件 0.0.7、SDK 0.0.5、TinyRT 0.0.4，版本分别来自各仓 VERSION；Bird v5、Wave v12 来自各应用 app.json。包格式、store 与 BLE schema 均为 1。公开开发钥仅用于开发预览；实际交付与下载以发布附件为准。旧内部包和目录需重建，不能直接复制到当前媒体。

从 `esp32` 目录运行下列命令。固件需先集成 TinyRT 并配置应用签名公钥；不配置公钥时不接受应用安装。核心与 SDK 分别固定在 `tinyrt`、`tinyrt-sdk` Git submodule，Flappy Bird 源码与打包说明见 [SDK 示例](../../tinyrt-sdk/examples/flappy/README.md)。应用业务编译为独立 Wasm 包，不编入宿主固件。

首次人工验收需先部署支持应用大厅、且信任包签名公钥的宿主固件。当前设备运行哪个构建、是否完成恢复，以对应实机报告为准。固件部署与下面的子应用安装是两个步骤；只传 `.trpkg` 不会给旧固件增加 TinyRT。部署完成后，同一 ABI/能力范围内新增或更新子应用无需重刷宿主。完整架构与 UI 入口见 [中间层交接说明](../../../docs/design/2026-10-01-tinyrt-handoff.md)。

## 拿到包后的人工操作

下面以 Windows PowerShell 为例。需要 Python 3.10+、可用的电脑 BLE 适配器，以及已经签名且与设备信任公钥匹配的包；单纯发送现成包不需要 ESP-IDF、C 编译器或 USB 数据线。USB 可以只用于供电。

第一次准备环境；已初始化子模块时可跳过第二行：

```powershell
Set-Location C:\projects\Git_Projects\EEBadge
git submodule update --init --recursive
Set-Location esp32
python -m pip install bleak
```

若本机有多个 Python，安装依赖和运行脚本必须使用同一个解释器。本次板测使用 `C:\Python314\python.exe`（Bleak 1.1.1）；可用 `& C:\Python314\python.exe -X utf8 ...` 替换下面的 `python -X utf8 ...`。

1. 设备进入“应用大厅”，点右上角 `+`，保持等待接收页面。普通固件 OTA 页不接受子应用包。
2. 在电脑运行下面的发送命令，把包路径换成收到的文件。只有一个设备广播时会自动选择；发现多个时脚本会要求指定地址，不替用户猜目标。
3. 首次配对时，等待终端提示，再输入设备显示的六位码并回车。后续同一绑定电脑通常无需再次输入。请使用普通交互式 PowerShell 窗口。
4. 等待终端最终输出 `"result": "installed"` 或 `"result": "already-installed"`。`PROGRESS` 到 100% 只代表字节传完；设备还须完成签名、Wasm 和目录检查，脚本再 QUERY 核对 app ID、版本、整包摘要与大小。
5. 新安装成功、脚本确认并断连后，设备返回大厅并选中新应用。点击封面启动 Flappy Bird，点击游戏区域或短按 KEY1 起跳；顶部返回或 KEY1 长按结束实例，再次打开应恢复最高分。

```powershell
python -X utf8 tools/cli/app.py "C:\Users\kingham\Downloads\my-app.trpkg"
```

本地已经生成过的 Flappy Bird 包可这样发送；换机器需要按 SDK 示例先生成，因为构建产物未提交 Git：

```powershell
python -X utf8 tools/cli/app.py tinyrt-sdk/examples/flappy/build/demo.sky-hop.trpkg
```

进入 Flappy Bird 后点击游戏区域或短按 KEY1 起跳，穿过管道得分，碰撞后点击橙色 OK 重开。最高分保存，并播放飞行、过关、碰撞和下落音效。退出使用宿主顶部返回或 KEY1 长按。

需要指定设备时：

```powershell
python -X utf8 tools/cli/app.py --scan
python -X utf8 tools/cli/app.py "C:\Users\kingham\Downloads\my-app.trpkg" --address AA:BB:CC:DD:EE:FF
```

这里的地址是占位符，应替换为扫描结果。对外统一使用 `.trpkg` 后缀；`.pkg` 仅保留旧文件名兼容，工具仍检查真实包内容。不能把 `.wasm` 或固件 `.bin` 改名冒充包。

### 人工验收清单

| 操作 | 应看到的结果 |
|---|---|
| 安装 Flappy Bird | 最终 `installed`，大厅出现对应封面，点击进入游戏 |
| 起跳、碰撞、重试、退出、重开 | 触摸或 KEY1 起跳；碰撞后橙色 OK 重开；重开恢复最高分 |
| 退出后重启设备 | 应用仍在，正常退出保存的最高分仍在 |
| 再传同一个原始包 | `already-installed`，不会新增第二张卡片或重写包；没有新传输时设备仍在等待页，手动取消返回 |
| 同 ID 更新 | 新清单版本必须增加；成功后目录仍只有该 ID 的一个应用，原 KV 存档保留 |
| 等待页点取消 | 退出接收窗口并关闭由该窗口开启的蓝牙 |
| 卸载后查询 | 目录移除该应用，后续重装从新存档开始 |

已配对电脑做查询、卸载时，先重新在设备点 `+`，再运行：

```powershell
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF storage
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF info --app-id demo.sky-hop
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF query "C:\Users\kingham\Downloads\my-app.trpkg"
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall "C:\Users\kingham\Downloads\my-app.trpkg"
```

查询/卸载命令使用包文件取得完整身份，必须使用**当前已安装版本的那个包**；旧版本包不能匹配已更新版本。高级入口默认不发起配对，首次使用可加 `--pair`。查询和卸载结束后手动取消接收页。

缺少原包，或设备隔离了损坏的包时，可以按 ID 让脚本读取设备当前完整身份再卸载：

```powershell
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF quarantine
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall --app-id demo.snake
```

`list` 只显示健康应用，`quarantine` 显示隔离项；隔离项仍占用容量。重新发送**相同原始签名包**可修复坏包并保留存档；同版本不同摘要仍拒绝。查询或存储 IO 错误不会被脚本当成允许覆盖的理由。

### 更换电脑或恢复失效配对

设备进入大厅 `+`，点击“重新配对”，在“更换配对设备？”提示中确认。取消确认不改变配对。确认后设备删除旧 BLE 对端记录，重新开放两分钟配对窗口，应用和存档保留；传输或验包期间不能执行此操作。

随后在旧电脑/手机系统蓝牙设置中移除这台吧唧的旧绑定，再运行发送脚本，输入新显示码。只移除电脑绑定无法清除设备端记录。重置失败时留在设备页重试；不要擦空整个 NVS。入口仅存在于设备本地 UI，没有远程解除绑定指令。

### 常见失败

| 现象 | 检查或处理 |
|---|---|
| 找不到设备 | 电脑蓝牙是否打开；设备是否停在大厅 `+` 接收页，是否已超时；重新打开接收窗口并扫描 |
| 找不到 SDK | 从主仓库根目录初始化子模块；不要只拷贝 `apps_push.py`，它还依赖 `tinyrt_push.py` 和 SDK 的安装器/协议文件 |
| 配对失败或没有 PIN | 已绑定设备只接受原绑定端；按上面的设备本地“重新配对”流程恢复，再清理电脑旧绑定 |
| 同 ID 包被拒绝 | 相同版本但内容变化或版本降低会冲突；开发更新必须递增 `app.json` 的 `version` 后重新打包签名 |
| `NO_SPACE` | 最多 16 个应用、单包 2 MiB；`storage` 查询总空闲及最大连续空闲区。原子更新需另有完整新包的连续暂存空间，空闲碎片不能合并使用 |
| 验证失败 | 检查公钥与 key ID、包摘要、ABI、导入函数、内存声明；有签名不代表 Wasm 兼容，SDK 的 `validate` 也只检查包信封 |
| 传输中断 | 保留原包，重新打开接收页后重试；当前不支持跨连接按字节续传，脚本会先查询是否其实已经提交 |
| 已到 100% 但结果不明 | 等待最终 QUERY 结果；若脚本失败，重新打开窗口查询同一包身份，不凭进度条判断安装成功 |

设备与电脑之间实际传的是 BLE GATT；串口控制台仅用于此前自动板测的导航和日志，本流程不需要它。真实手机兼容性仍需单独验收；Wi-Fi 传输已移除。

## 使用流程

1. 在吧唧菜单打开“应用大厅”（沿用原游戏图标），点击右上角 `+`；空目录也可点击中央卡片。
2. 页面开启专用于应用包的蓝牙接收窗口。首次连接按设备显示的六位码完成系统配对；已绑定电脑直接连接。
3. 电脑发送签名包。进度到 100% 后仍须等待验签、Wasm 检查和目录提交，成功后返回大厅。
4. 左右滑动中央卡片选择应用，点击运行；应用顶部返回按钮或未被Guest订阅的KEY短按结束实例并返回大厅；订阅KEY1的游戏保留长按Host返回。

```powershell
python -m pip install bleak
python -X utf8 tools/cli/app.py tinyrt-sdk/examples/flappy/build/demo.sky-hop.trpkg
```

首次需要按 SDK 说明编译并签名生成示例包；`build` 产物不进入源码库。Windows 自动请求配对，交互式输入设备显示码。其它平台通过系统配对代理处理认证。多设备同时出现时明确指定地址；`.pkg` 和 `.trpkg` 都按相同包头解析，扩展名不代表另一种格式。

```powershell
python -X utf8 tools/cli/app.py --scan
python -X utf8 tools/cli/app.py path/to/app.pkg --address AA:BB:CC:DD:EE:FF
python -X utf8 tools/cli/app.py path/to/app.pkg --address AA:BB:CC:DD:EE:FF --no-pair
```

发送脚本先检查本地包头/大小，再连接；最终成功依据设备 QUERY 返回的完整 app ID、版本、SHA-256 与大小。签名与 Wasm 校验由设备执行。默认 BLE 分片 20 字节，支持 MTU 23。相同完整身份重复发送返回 `already-installed`，无需重写；设备未发生新传输时保持等待页，按取消返回即可。

接收页等待超过 120 秒、传输进度停滞超过 30 秒会尝试关闭蓝牙并显示超时。取消或 KEY 短按关闭窗口；关闭失败保留页面供重试。安装成功会在客户端完成确认并断连后返回大厅并关闭蓝牙。短暂传输状态通过内存快照保留，不因正常断连抹掉成功。此页面拒绝 firmware/asset target；固件 OTA 和素材仍由原入口开启。

如果已提交安装但客户端尚未 QUERY 相同身份，成功页会保留最多两分钟的重连查询机会，避免 FINISH 回复丢失时过早关闭蓝牙；用户仍可手动返回。QUERY 观察不改变协议格式。

开发管理操作仍使用 SDK 委托入口，先在大厅点击 `+`：

```powershell
python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall path/to/app.trpkg
```

大厅不循环：第一张左侧、末尾“添加”卡右侧没有邻居。选中应用后点底部灰色“删除”按钮，确认后删除应用及其 KV 存档（不再支持长按删除）；排队期间禁止重复操作。手机界面仍处于原型阶段；包内资源已有init/event只读`asset_read`接口，每次最多4096字节。卡片优先显示包内封面，无封面时使用按 app ID 生成的配色与首字母。传输、验包、包库和运行服务已经分层，当前应用包通过 BLE 接收，USB 尚只支持固件升级。

以下截图由生产 LVGL 页面与实际字体生成，套用 466×466 圆形可视范围；桌面目录仅展示当前 Flappy Bird，封面来自该示例的真实素材，不是设备照片。

| 应用大厅 | 蓝牙接收 |
|---|---|
| ![应用大厅](screenshots/app-hall.png) | ![接收页](screenshots/app-receive.png) |

## 游戏与手机管理接口

旧 NES Maze 与其他旧 demo 已从 SDK 删除，历史板测结果仍保留在验收记录中；当前示例为 [Flappy Bird](../../tinyrt-sdk/examples/flappy/README.md) 与 [Wave](../../tinyrt-sdk/examples/wave_sim/README.md)。

手机/PC 可分页列出最多 16 个应用，`storage` 查看 Flash 和 RAM，`info` 查看标题、完整身份、签名 key ID 与权限，`uninstall --app-id` 先读取当前完整身份再删除。网站通过 `(app_id, version, sha256, key_id)` 匹配目录；签名者是否官方由网站受信目录判定，设备不信任自报“官方”标题。手机协议实现见 `app/src/protocol.ts`，当前只验证协议，未验收真实手机。

### 格式 1 / AOT 安装与手机协商

当前唯一包格式1使用`TRPKG001`、256字节头与16字节section表项，可包含Wasm、受信目标AOT与resources，整包上限2 MiB。SDK开发者执行`pack <app> --aot --development-key --wamrc path/to/wamrc.exe`，用固定编译器生成并签署开发AOT；app_id须为非空`demo.`后代，设备显式开启DEVELOPMENT授权与开发钥开关。受控发布方签名流程见 [开发与发布说明](TINYRT_DEVELOPER_RELEASE.md#受信-aot-编译与服务器签名)。`validate` 成功只证明签名信封，设备仍须检查 AOT 授权、目标、兼容 ID、导入、内存与执行保护。

已配对设备在大厅 `+` 接收窗口内，可从 `esp32` 目录查询：

```powershell
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF runtime
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF info --app-id demo.sky-hop
```

手机实现先读HELLO：bit6（64）表示PACKAGE_SECTIONS。当前格式1安装与详情查询需要此位，没有此位直接提示宿主不支持。声明该位的固件提供 `RUNTIME_INFO=0x1B`：空请求、136 字节回复，包含实际启用的后端、目标、compat ID、选项摘要和源码提交；关闭AOT时所有AOT/profile字段为零；`package_formats`只报格式1位（1）。

APP_INFO只接受70字节schema1请求（`u16=1 + identity68`），返回248字节schema1详情，`package_format=1`。旧68字节请求与164字节回复已移除。手机必须校验schema、未知位、完整身份、UTF-8和section尺寸；总长包括section表项、最小4字节对齐及AOT元数据，不能套用直接载荷的`256+wasm+assets`等式。STORAGE 仍为92字节；管理消息的2字节 status 与载荷合计不得超过256字节。详细偏移见 [BLE 合同](../../tinyrt/specs/package.md#ble-协商合同)，可复用 [SDK 客户端](../../tinyrt-sdk/protocol/client.py) 的 `runtime_info` / `app_info` 校验逻辑。

`selected_backend=1` 为 Wasm、2为 AOT；带 AOT 但回退 Wasm 时，`fallback_reason` 为1（禁用）、2（目标不同）或3（格式/compat 不同），界面应显示“兼容模式，性能降低”。安装成功和实际选择 AOT 是两件事，应查询详情确认。ESP32-S3 与 ESP32-S31 必须分别构建、校验和签名 AOT 产物；不能只改包内 CPU 名称复用机器码。当前 S3 与 S31 均已接入 AOT，S31 配置要求匹配 AOT；S31 包使用 `--target esp32s31` 和对应固定编译器生成。

旧 NES Maze 的性能测量仅属于历史版本；参见 [实机记录](reports/TINYRT_VALIDATION_20261001.md#最终连续运行验收)。不能套用于当前 Flappy Bird。

## 存储边界

| 内容 | 当前实现 |
|---|---|
| 安装包 | S3 为 4992 KiB（0xB10000）、S31 为 3968 KiB（0xC10000）；均含两个 4 KiB 目录扇区，数据区分别为 4984 / 3960 KiB；最多 16 项、单包 2 MiB，以 4 KiB 对齐的可变连续区间分配 |
| 更新 | 另找足够连续空闲区写入和校验，再提交目录；保留旧包直至提交，空间不足在擦写前拒绝，未实现自动压缩整理 |
| 应用状态 | 独立 64 KiB ESP-IDF NVS；按 app ID 隔离，每应用最多 16 个 i32，更新保留，卸载清除 |
| 文件系统 | 尚无应用文件名、目录或任意文件读写；`asset_read`只读当前签名包resources，包库不是通用FS |
| 素材 | 公共素材区缩为 5 MiB，仍使用 EEAS；应用包和存档分别有独立分区 |

板级适配严格检查八个显式分区及 16 MiB Flash。当前可变区间目录使用`TRDIR001`、format=1。旧三槽目录虽然使用同一magic与格式数字，其slot记录语义和包布局完全不兼容；core不提供旧解码器。必须备份、按部署方案清空包库并重新构建安装当前包，不能仅OTA固件完成迁移；先读 [迁移说明](reports/TINYRT_MIGRATION.md)。干净固件交付见 [开发者验收](TINYRT_DEVELOPER_RELEASE.md)。

Flappy Bird 使用应用 KV 保存最高分，正常离开时提交；当前包的桌面验证与真机验收状态见示例 README。

KV 变化先留在实例 RAM，普通保存尝试按 manager 全局五秒合并，跨应用切换保留计时；正常退出强制提交。保存失败也消耗普通周期；故障实例不再调用 stop，丢弃未保存 RAM。正常停止、manager 重建和设备重启是限频例外，因此不承诺操作者频繁启停下的物理写入硬上限。正常调度下突然断电可能损失最近约五秒加调度延迟的变化；存储故障时没有这个时间保证。

## 宿主签名信任配置

默认无受信任应用钥，拒绝安装。单发行者可使用 `TINYRT_TRUSTED_PUBLIC_KEY`、`TINYRT_TRUSTED_KEY_ID` 和 `TINYRT_TRUSTED_APP_PREFIX`；多个发行者使用 `TINYRT_TRUST_MANIFEST` 指向 JSON。两种方式互斥，公钥是 65 字节 SEC1 P-256：

```json
{"keys":[
  {"key_id":100,"public_key":"publisher-a.sec1","app_id_prefix":"acme.","enabled":true},
  {"key_id":200,"public_key":"publisher-b.sec1","app_id_prefix":"studio.","enabled":true}
]}
```

公钥路径相对于清单；`acme.` 只允许非空后代，例如 `acme.timer`，不匹配 `acmeevil.timer`。无末尾点时为精确 app ID；空字符串仅用于统一发行者的全域权限。重叠范围意味着显式允许对应钥更新同一 ID，换钥前应评估旧包与存档。`enabled:false` 从固件信任表排除该钥；吊销通过宿主固件配置交付，尚无在线信任更新服务。

公开开发钥需要额外显式配置 `TINYRT_ALLOW_DEVELOPMENT_KEY=ON`，适合测试设备。量产须使用受控私钥签名并关闭此选项及 `CONFIG_TINYRT_TEST_CONSOLE`。信任生成器会校验重复 key ID、公钥曲线和范围字符；它不生成或管理正式私钥。使用新增信任工具测试时需要 SDK 的 `cryptography` 依赖；仅发送已有包仍只需要 Bleak。

每条信任记录还可设置 `aot_authority`：省略或 `none` 仅允许 Wasm；`release` 授权受控发布者；`development` 仅用于显式开启且限制 `demo.` 的开发 AOT。PUBLIC 演示私钥人人可用，不能证明“官方发布者”，生成器即使允许该公钥，也拒绝赋予它 `release`。AOT 固件 profile、CMake 变量和公钥轮换见 [固件配置](TINYRT_DEVELOPER_RELEASE.md#aot-固件-profile-与构建变量)。

## 验证方法

```powershell
python -X utf8 -m unittest discover -s tools/tests -p test_apps_push.py -v
```

真实 LVGL 测试覆盖中央卡片滑动与点击、加号、配对码、进度/验包/成功/失败、停止失败重试、超时、充电不抢页、返回及反复重进。`tests/tinyrt/service_review` 覆盖包专用接收窗口与服务所有权；`tools/ui_tests` 的 BLE stop 测试覆盖 host 停止失败和 deinit 失败后的清理重试。主机测试替换射频/存储服务，不代表硬件验收。

板测使用真实 `apps_push.py` 进程与 Windows BLE。开发固件可开启 `CONFIG_TINYRT_TEST_CONSOLE`：`APP_TEST_HALL/ADD/OPEN` 将动作交给 LVGL 任务，`ADD/OPEN` 执行与按钮相同的回调；`APP_TEST_UI/STATUS/FRAME` 用于观察。串口仅用于测试导航和日志，应用字节走真实蓝牙；这不等于人工手指触摸或摄像头屏幕验收。生产默认关闭该控制台。

`CONFIG_TINYRT_AOT`、`CONFIG_TINYRT_PERFORMANCE`、`CONFIG_TINYRT_TEST_CONSOLE` 当前均默认关闭。性能计数器和测试控制台须在专用验证构建中显式开启；发布构建保持后两者关闭。性能计数器的回调/绘制耗时及 frame 计数不能直接当作屏幕整机 FPS。

S31 包库总容量小于两个完整 2 MiB 包之和；单包上限不保证最大包可原子更新，需查询实际连续空闲区。分区来源见 [固件布局](../../../README.md#分区布局)。

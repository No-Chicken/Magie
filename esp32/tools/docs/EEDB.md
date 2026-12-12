# EEDB：吧唧 USB 调试桥

EEDB 是 Magie 的 USB 调试桥，让电脑通过一根 USB 线操作吧唧，类似 Android 的 adb：点击和滑动屏幕任意位置、按键、注入手柄与姿态、截屏、读取界面控件、启停与卸载应用。人可以手敲命令，AI 和测试脚本可以拿 `--json` 结构化结果做"看屏幕 → 操作 → 再看"的闭环。

**EEDB 只存在于开发固件里。** 发布固件不编译这段代码，不是"有但关着"。

配图由 [img/eedb/gen_figs.py](img/eedb/gen_figs.py) 生成。

![总体结构](img/eedb/fig1-architecture.png)

## 1. 开发固件与发布固件

![两套构建](img/eedb/fig7-build.png)

| | 发布（默认） | 开发 |
|---|---|---|
| 配置 | 通用和 S31 默认配置加 [`sdkconfig.release`](../../sdkconfig.release) | 通用和 S31 默认配置加 [`sdkconfig.dev`](../../sdkconfig.dev)（`CONFIG_MAGIE_EEDB=y`） |
| 构建目录 | `build-s31-v2/` | `build-s31-dev/`（CMake 参数 `-DMAGIE_DEV=ON`） |
| 版本号 | `VERSION` 文件中的版本 | 同版本加 `-dev` |
| 设备上 | 没有 EEDB | 屏幕顶部正中一个小圆点：橙色 = 开发固件，绿色 = 电脑在线 |
| 烧录 / 升级 | `flash_all.py` / `ota.py` | `flash_all.py --dev` / `ota.py --dev` |

防止开发固件流到用户手里：

- 顶层 CMake 在 `CONFIG_MAGIE_EEDB` 打开、却没有 `-DMAGIE_DEV=ON` 时直接报错，发布目录不可能编进 EEDB。
- `flash_all.py` 检查构建目录 `project_description.json` 中的版本，`ota.py` 读取待发镜像内的版本。两个工具都要求 `-dev` 版本加 `--dev`，发布版本省略该参数。
- 设备 INFO JSON 带 `"eedb":true`，手机端与 `ota.py --info` 能识别开发设备。
- 工具测试 `tools/tests/test_eedb_proto.py` 检查发布默认配置里没有打开 EEDB。

只支持 S31 V2。专用蓝牙台架在开发配置上额外启用 `MAGIE_BLE_HIL`，版本后缀为 `-hil-dev`。[HIL 台架首次配对](#hil-台架首次配对)

## 2. 快速开始

按[固件构建说明](../../README.md#构建与烧录)准备签名密钥，在 `esp32/` 下运行。空白测试板可用下方的串口烧录命令。已有兼容固件的设备可打开「固件升级」，改用 `python tools/cli/ota.py --dev --transport usb --port COM11`。

```powershell
# 首次会自动配置 build-s31-dev/（启用 EEDB 开发配置）、构建并烧录
python tools/cli/flash_all.py --port COM11 --dev

python tools/cli/eedb.py devices                 # 找到开发设备
python tools/cli/eedb.py screencap -o shot.png   # 截屏
python tools/cli/eedb.py ui tree                 # 当前页面的可点击控件和坐标
python tools/cli/eedb.py tap 233 400             # 点一下
```

依赖：`pyserial`；截屏转 PNG 需要 Pillow（没有时保存原始 RGB）。打开串口时不拉 DTR/RTS，不会复位芯片；固件日志照常从同一个口输出。

### 用 USB 填写轻应用的文本框

EEDB 不再提供文本命令。开发版和正式版都通过 EEOT 的 ACC 消息接收有线文字和手柄输入，协议见 [acc_proto 协议「USB 数据线」](../../components/acc_proto/PROTOCOL.md#usb-数据线eeot-acc)。打开使用 `text_focus` 的轻应用后，在固件仓库运行 `python tools/dev/usb_input.py --port COM9 --text-only`，点输入框后按提示输入。同一个串口同时只能由一个程序打开，先关闭占用该端口的 `eedb.py` 或串口监视器。

## 3. 命令行 `tools/cli/eedb.py`

| 命令 | 作用 |
|---|---|
| `devices` | 列出 USB 上的吧唧，标出哪些是开发固件 |
| `status` | 当前页面、应用状态与 session、电量、内部 RAM 和 PSRAM 的空闲量及最大连续空闲块、注入状态、pogo 外设链路统计 |
| `--port COMx pair --address ADDR --hil-key FILE` | Windows 用单板台架密钥验证首次配对，仅适用于签名 HIL 固件及其独立蓝牙身份 |
| `screencap -o shot.png [--half]` | 截屏；`--half` 为 233×233，传得更快。圆屏外区域透明 |
| `ui tree [--max 64]` / `ui page` | 可点击控件（类型、文字、矩形、选中 / 禁用）/ 当前页面名 |
| `tap X Y [--hold MS]` | 点击；`--hold` 按住时长（长按用 600 以上） |
| `swipe X1 Y1 X2 Y2 [--ms 250]` | 滑动，设备端按 20 ms 步长插值 |
| `touch down\|move\|up X Y` | 原始触点，自己拼手势 |
| `key short\|double\|long\|down\|up [--power]` | KEY1（或电源键）；电源键没有 `long`（由 PMIC 硬件处理） |
| `pad BUTTON... [--lx N --ly N --rx N --ry N --lt N --rt N] [--hold MS]` / `pad off` | 手柄（与 pogo 手柄同一条路径），按键名见 [specs/gamepad.md](../../tinyrt-sdk/specs/gamepad.md)；HOME 不能注入 |
| `keypad` | 键盘当手柄：方向键 / WASD 十字键，J=A，K=B，U=X，I=Y，Enter=START，Backspace=SELECT，Q 退出。读取真实按住状态，按多久就按多久（Windows）；在 Windows Terminal 里运行时会读取全局按键，期间别在其他窗口打字 |
| `motion AX AY AZ` / `motion off` | 姿态覆盖（mg），`off` 恢复真实 IMU |
| `mic record --seconds 5 -o out.wav [--features out.csv] [--gain 24]` | 录制麦克风音频，输出 WAV、同名 JSON 和可选的特征 CSV，格式见[第 5 节](#5-线协议) |
| `apps list` / `apps launch ID` / `apps stop` / `apps remove ID` | 应用列表、启动、退出、卸载（卸载会清掉存档） |
| `install PKG.trpkg` | 像人一样：在应用大厅里向左翻到"添加应用"并点开，再交给现有的 USB 安装流程（先进入大厅） |
| `logcat [--seconds N]` | 显示固件日志 |
| `reboot` | 软复位 |
| `crashlog` | 读取最近一次异常复位记录和累计次数 |

全局参数：`--port COMx`（只有一台开发设备时自动选择）、`--json`（结果输出为一行 JSON）、`--timeout`。退出码：0 成功；1 设备返回错误；2 连接或超时；3 找不到开发固件。

坐标是 LVGL 逻辑坐标，0..465，左上角为原点。

操作提示：

- 空闲超时后会锁屏，锁屏时滑动和点击不响应；`key long` 解锁。
- 上拉 Home（`swipe 233 420 233 120`）打开菜单，左右滑把目标转到正中再点中间（`tap 233 233`）。菜单四项循环：设置 → 固件升级 → 图片传输 → 应用大厅。
- 控件树里菜单卡和应用封面多为纯图标；文字常挂在全屏容器上，定位时结合截图。
- 开发固件也能这样无人值守升级：导航到"固件升级"页，再运行 `python tools/cli/ota.py --dev --transport usb`。

### 异常复位记录

发生 panic、看门狗超时或掉压复位后，固件会在下次启动时将最近一次记录保存到 NVS。发布固件只保存复位原因、固件版本、构建指纹和累计次数。开发固件还会保存复位前最近的白名单诊断事件，事件仅使用固定文字。若上次运行的固件版本和构建指纹无法恢复，对应字段显示为 `unknown`。

异常复位记录通过开发固件的 USB 调试桥读取。保留 NVS 升级到开发固件后，可以读取发布固件保存的记录。`crashlog` 为只读命令，可以重复读取。`--json` 将文本放在 `crashlog` 字段，无记录时该字段为空字符串。

开发版还启用 [Flash 核心转储](../../sdkconfig.dev)。发生 panic 时，ESP-IDF 尝试把转储写入 `coredump` 分区，解码需要同次构建的 `magie.elf`。`crashlog` 只读取上述 NVS 记录。[发布版](../../sdkconfig.release)关闭核心转储。

### 给 AI / 脚本用

```powershell
python tools/cli/eedb.py --json ui tree
python tools/cli/eedb.py --json screencap -o step1.png --half
```

也可以从 `esp32/` 目录在 Python 中调用[协议模块](../internal/eedb_proto.py)。以下示例读取控件树、点击屏幕并截取半分辨率画面。

```python
import serial
from tools.internal import eedb_proto as eedb

port = serial.Serial(port=None, baudrate=115200, timeout=0.05)
port.dtr = port.rts = False
port.port = "COM11"
with port:
    bridge = eedb.Bridge(port)
    print(bridge.json(eedb.UI_TREE, bytes([64])))
    bridge.tap(233, 400)
    w, h, rgb565 = bridge.capture(scale=2)
```

## 4. 行为与安全

![安全层次](img/eedb/fig6-security.png)

**输入走真实输入链**，和手指、实体键的行为一致：

![输入注入](img/eedb/fig4-input.png)

- 触摸：一个虚拟 LVGL 触摸设备与物理触摸并列，宿主页面和子应用都能收到。手指一按下，正在进行的注入手势立即取消。
- 按键：注入叠加在 BSP 的物理电平上，经过同样的去抖和单击 / 双击 / 长按判定。
- 手柄：调用和 pogo 手柄相同的 `svc_apps_gamepad()`，子应用收到 kind 8。
- 姿态：替代 IMU 快照送给订阅 MOTION 的子应用。
- **自动松开**：2 s 没有收到任何 EEDB 帧，所有仍按住的注入（触摸、按键、手柄）自动松开，姿态覆盖关闭。

**截屏**：

![截屏流程](img/eedb/fig5-screencap.png)

- 抓的是当前 LVGL 屏幕，不含顶层弹窗（`lv_layer_top`）。子应用直出画面时，设备会短暂切回画布路径再抓，截完恢复。
- 截屏、控件树和页面名都在 LVGL 任务里执行：子应用运行时 LVGL 几乎一直持锁，从外部任务抢锁会超时。
- 缓冲按需从 PSRAM 申请，`RELEASE` 或 5 s 不读自动释放。
- BLE 配对码显示期间，截屏和控件树都返回 `PRIVATE`。检查与取图、读控件在同一个 UI 任务中执行。

**能力白名单**：只有第 5 节列出的命令。没有内存读写、shell、设置 / NVS 写入、配对密钥、Flash 擦写；安装仍走应用包路径，OTA 验签不变。请求按定长校验，每秒最多 50 条，触摸注入队列 16 点。

开发版由 EEDB 任务统一读取 USB，按帧头和长度分派调试命令与 EEOT 数据。固件升级、素材传输、应用安装和有线输入都走 EEOT。安装窗口打开时仍可发送调试命令，输入文本或应用包里的字节只归所属的那一帧处理。

### HIL 台架首次配对

台架镜像版本以 `-hil-dev` 结尾，广播名为 `MagieHIL`，使用独立的蓝牙地址和绑定库。以下步骤适用于 Windows、S31 V2 和 ESP-IDF 6.1。准备带子模块的源码后，从仓库根目录进入工程。EIM 安装在非默认位置时，将 `MAGIE_IDF_PROFILE` 指向本机的 `Microsoft.v6.1_profile.bat`。[固件构建与 RSA 签名配置](../../README.md#构建与烧录)

```powershell
git submodule update --init --recursive
Set-Location esp32
python -m pip install pyserial bleak winrt-Windows.Devices.Bluetooth winrt-Windows.Devices.Enumeration
```

**生成单板密钥。** 将示例中的 `bench-01` 换成该板的固定编号。密钥保存在当前 Windows 用户的本地应用数据目录，首次创建使用独占模式。后续为同一台架构建时复用原文件。

```powershell
$hilKeyDir = Join-Path $env:LOCALAPPDATA 'Magie\hil-keys'
$hilKey = Join-Path $hilKeyDir 'bench-01.key'
New-Item -ItemType Directory -Force -Path $hilKeyDir | Out-Null
if (-not (Test-Path -LiteralPath $hilKey)) {
    @'
import secrets, sys
with open(sys.argv[1], 'xb') as key_file:
    key_file.write(secrets.token_bytes(32))
'@ | python - $hilKey
    if ($LASTEXITCODE -ne 0) { throw '台架密钥创建失败' }
}
if ((Get-Item -LiteralPath $hilKey).Length -ne 32) { throw '台架密钥必须恰好为 32 字节' }
```

**构建签名镜像。** 32 字节密钥用于 HIL 蓝牙认证，RSA-3072 私钥用于固件签名。为已有板做 OTA 时，使用其当前固件信任的签名密钥。新建独立开发板按上述固件构建说明建立自己的签名链。每块板使用独立的构建目录和 `sdkconfig`。

```powershell
$hilBuild = 'build-s31-hil-bench-01'
$hilCMakeKey = $hilKey.Replace('\', '/')
.\tools\dev\idf.cmd -B $hilBuild -DIDF_TARGET=esp32s31 "-DSDKCONFIG=$hilBuild/sdkconfig" -DMAGIE_DEV=ON -DMAGIE_BLE_HIL=ON "-DMAGIE_BLE_HIL_KEY_FILE:FILEPATH=$hilCMakeKey" build
if ($LASTEXITCODE -ne 0) { throw 'HIL 固件构建失败' }
Get-FileHash -Algorithm SHA256 -LiteralPath "$hilBuild/magie.bin"
```

HIL 密钥嵌入镜像。将密钥文件、整个 HIL 构建目录（包括 ELF 和未签名镜像）及签名后的 `magie.bin` 限于授权台架人员访问，排除在代码提交、客户固件与公开制品之外。授权的另一台 Windows 电脑可用该板原有的 HIL 密钥运行配对工具，或用自己的单板密钥为独立测试板构建配套镜像。

**安装与配对。** 以下用 `COM9` 举例。将它换成该台架的 USB 端口。在已有兼容固件的台架上打开「固件升级」，通过 USB OTA 安装刚构建的签名镜像。

```powershell
$hilPort = 'COM9'
python tools/cli/ota.py "$hilBuild/magie.bin" --dev --transport usb --port $hilPort
if ($LASTEXITCODE -ne 0) { throw 'HIL 镜像安装失败' }
```

空白测试板的首次烧录使用同一个 HIL 构建目录，直接运行 `python tools/cli/flash_all.py --port $hilPort --dev --build-dir $hilBuild --skip-build`。重启后从所选 USB 端口读取 HIL 地址，并核对出厂序列号。

```powershell
$hilDevices = python tools/cli/eedb.py --json devices | ConvertFrom-Json
$hilBoard = @($hilDevices | Where-Object { $_.port -eq $hilPort -and $_.firmware -like '*-hil-dev' -and $_.hil_ble_address })
if ($hilBoard.Count -ne 1) { throw '指定 USB 端口上找不到 HIL 固件' }
$hilBoard | Select-Object port, serial, firmware, hil_ble_address
$hilAddress = $hilBoard[0].hil_ble_address
```

在台架的「设置 → 配对」中点「开始配对」。首次配对要求台架和 Windows 均处于未绑定状态。CLI 成功后返回 `paired: true` 和所验证的地址。后续测试可直接复用这项台架绑定。

```powershell
python tools/cli/eedb.py --port $hilPort --json pair --address $hilAddress --hil-key $hilKey
```

工具核对 USB 报告的台架身份和同地址广播，再通过 Windows 发起带认证的 BLE 配对。设备在本次 DISPLAY 阶段产生 16 字节公开挑战。两端以单板密钥计算 `HMAC-SHA256(key, challenge)`，把摘要开头 4 字节按大端无符号整数取值，对 1,000,000 取模并补齐六位。工具仅在内存中提交本次证明，随后查询 Windows 的绑定记录。屏幕显示验证码期间截屏仍返回 `PRIVATE`。这项结果覆盖台架身份的绑定与传输；产品身份的首次配对另行通过设备显示的六位码和 Windows 或手机系统提示验收。

## 5. 线协议

设备端的[帧解析和命令长度表](../../components/svc/devtools/svc_eedb_frame.c)与 Python 端共用测试向量。PC 工具从 [eedb_proto.py](../internal/eedb_proto.py) 导入协议，其中通用编解码与 `Bridge` 来自 [SDK 的 debug_bridge.py](../../tinyrt-sdk/protocol/debug_bridge.py)，Magie 补充异常复位与 HIL 命令。

![帧格式](img/eedb/fig2-frame.png)

```
"EEDB" | ver:u8=1 | type:u8 | seq:u32 | length:u32 | payload | crc32:u32
```

- 小端；CRC32 与 zlib 相同，覆盖 ver..payload。帧外字节是固件日志。
- 响应 `type|0x80`，`seq` 原样带回，payload 以 `status:u16` 开头。每个请求有且只有一个响应，设备一次只处理一个请求。
- 请求 payload 最多 256 字节，长度必须等于下表定义；响应数据最多 4096 字节。
- **S31 上回复会晚一拍**：USB Serial/JTAG 驱动常把一条回复留在设备发送端，直到设备下一次写出才一起发出。客户端应在每个请求后紧跟一个 `HELLO`（不同 seq），设备回复 HELLO 时就把上一条推出来；多出的 HELLO 回复按 seq 丢弃。请求之间至少隔 21 ms，避免触发每秒 50 条的限速。`eedb_proto.py` 已这样实现；截屏分块用两个 `READ` 在途的流水线，最后补一个 HELLO。EEOT（`ota_transport.py`）用同样的办法补发 `INFO`。

| type | 命令 | 请求 payload | 响应数据 |
|---|---|---|---|
| 0x01 | HELLO | 空 | JSON：`proto`、`firmware`、`width`、`height`、`data_max`、`serial`（出厂 MAC 的 12 位十六进制） |
| 0x02 | STATUS | 空 | JSON：`page`、`app_state`、`session`、`battery`、`heap`、`psram`、`heap_largest`、`psram_largest`、`held`、`accessory`、`rx_dropped` |
| 0x03 | REBOOT | 空 | 空，随后软复位 |
| 0x04 | CRASHLOG | 空 | UTF-8 文本，首行 `crashes=N`，次行 `reason=… firmware=… build=…`，后续为可用的诊断事件。无记录返回 `NOT_FOUND`，读取失败返回 `FAILED` |
| 0x05 | HIL_PUBLIC_CHALLENGE | 空 | HIL 固件在本次配对窗口的 DISPLAY 状态返回 16 字节公开挑战，其他状态返回 `NOT_FOUND`。普通开发固件返回 `NOT_SUPPORTED`。HIL 的 `HELLO` 另含 `hil_ble_address`。 |
| 0x10 | TOUCH | `action:u8`（0 按下 / 1 移动 / 2 抬起）`x:i16 y:i16` | 空 |
| 0x11 | TAP | `x:i16 y:i16 hold_ms:u16`（0 = 60 ms，≤ 3000） | 空，手势完成后返回 |
| 0x12 | SWIPE | `x1 y1 x2 y2:i16 ms:u16`（50..3000） | 空，手势完成后返回 |
| 0x20 | KEY | `key:u8`（1 KEY1 / 2 电源）`action:u8`（0 按下 / 1 抬起 / 2 短按 / 3 双击 / 4 长按） | 空 |
| 0x21 | GAMEPAD | `buttons:u32 lx ly rx ry:i8 lt rt:u8 connected:u8`；bit16..23 必须为 0 | 空 |
| 0x22 | MOTION | `enable:u8 ax ay az:i16`（mg，±16000） | 空 |
| 0x30 | CAPTURE | `scale:u8`（1 / 2） | `w:u16 h:u16 size:u32 format:u8`（0 = RGB565 小端） |
| 0x31 | READ | `offset:u32 len:u16`（1..4096） | 截屏原始字节 |
| 0x32 | RELEASE | 空 | 空 |
| 0x40 | UI_TREE | `max_nodes:u8`（1..64） | JSON：`page`、`nodes[]`（`type x y w h checked disabled text`）、`truncated` |
| 0x41 | UI_PAGE | 空 | JSON：`page` |
| 0x50 | APP_LIST | 空 | JSON：`state`、`session`、`apps[]`（`id version size backend fallback`） |
| 0x51 | APP_LAUNCH | `app_id:char[64]`（0 结尾，余下补 0） | `session:u32` |
| 0x52 | APP_STOP | 空 | 空 |
| 0x53 | APP_REMOVE | `app_id:char[64]` | 空 |
| 0x60 | MIC_START | `blocks:u32 gain:i8 features:u8` | 实际增益 u8。每块 10 ms，gain=-1 继承应用增益或使用默认 24 dB，features=0/1 |
| 0x61 | MIC_READ | 空 | `lost:u32 done:u8` 后跟 0..11 块，每块依次为 PCM16 LE ×160、ABI 特征帧 32 B、实际增益 u16、L1 输入 flags u16、录音块序号 u32 |
| 0x62 | MIC_CLOSE | 空 | 释放调试录音，结束单独发起的采集 |

`python tools/cli/eedb.py mic record --seconds 5 -o out.wav --features out.csv` 保存 16 kHz 单声道 PCM 和设备计算的特征，并在 WAV 旁生成同名 JSON。可用 `--gain 0..42` 选择增益，向下取整到 6 dB 档。有应用采集时复制同一批样本，显式请求不同增益会返回 BUSY。录音期间屏幕顶部显示红点，锁屏、熄屏或退出正在采集的应用会终止录音。USB 超过两秒不读取也会回收调试缓冲。

JSON 中 `start_ms` 为首个采样对应的设备毫秒时间。`playback`、`settling`、`overrun` 记录 L1 输入标志覆盖的采样区间，均为左闭右开。`settling` 仅包含硬件建立期，L1 自身的窗口预热由回放重新计算。`gain_changes` 含每次变化的采样位置和新增益。独立的调试环在 USB 读取过慢时丢最旧块，`overrun_count` 以 10 ms 块计数，`gaps` 标明位置。WAV 用零填补缺口，CSV 只写实际收到的帧。即使中途接入正在录音的应用，调试特征也从本次 WAV 的第一块开始计算。

状态码：0 OK、1 BAD_LEN、2 BAD_ARG、3 BUSY、4 NOT_SUPPORTED、5 PRIVATE、6 RATE_LIMIT、7 NOT_FOUND、8 TIMEOUT、9 FAILED。

测试向量：`TAP(233,120)`、seq=7 的请求为 `45 45 44 42 01 11 07 00 00 00 06 00 00 00 e9 00 78 00 00 00 dd 86 59 48`，OK 响应为 `45 45 44 42 01 91 07 00 00 00 02 00 00 00 00 00 e6 1e fd 57`。

## 6. 实现位置

| 层 | 文件 |
|---|---|
| 帧与命令长度表（纯 C） | `components/svc/devtools/svc_eedb_frame.c` |
| 命令分发、注入、截屏缓冲、自动松开 | `components/svc/devtools/svc_eedb.c` |
| svc 与 ui 的接缝（触摸队列、ui 能力注册） | `components/app_bridge/app_debug.c` |
| 虚拟触摸、截屏、控件树、DEV 角标 | `components/ui/ui_debug.c` |
| 按键注入 | `components/bsp_magie/bsp_button.c`（`bsp_button_inject()`，仅开发固件声明） |
| USB 共享读取 | `components/svc/transfer/svc_ota_usb.c`（`svc_ota_usb_ingest()`） |
| 异常复位记录 | `components/svc/devtools/svc_crashlog.c` |
| PC 工具与测试 | `tools/cli/eedb.py`、`tools/internal/eedb_proto.py`、`tools/tests/test_eedb_proto.py`、`tests/host/eedb/` |

改帧格式或命令表时，同步设备端与 Python 端的对应实现，并更新两边共用的测试向量和本文第 5 节。

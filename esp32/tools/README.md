# tools

以下命令都在 `esp32/` 目录下运行。

| 要做的事 | 命令 |
|---|---|
| 全烧录（测试板，串口） | `python tools/cli/flash_all.py --port COM11 [--skip-build] [--assets build/assets.bin]` |
| 固件 OTA | `python tools/cli/ota.py --transport ble`；`python tools/cli/ota.py --transport usb --port COM11` |
| 素材（图片 / GIF） | `python tools/cli/assets.py push photo.png --name sunset` |
| 应用（打包 / 安装 / 管理） | `python tools/cli/app.py app.trpkg`、`python tools/cli/app.py build <应用目录> --install` |
| 向前台轻应用输入文字 | 在已绑定的电脑上运行 `python tools/dev/ble_input.py`，按提示填写字段；用数据线时运行 `python tools/dev/usb_input.py --port COMx`，还能发手柄状态。[SDK 的 Wi-Fi 输入模板](https://github.com/No-Chicken/tinyrt-sdk/tree/main/templates/wifi_input) |
| USB 调试（仅开发固件，类似 adb） | `python tools/cli/eedb.py screencap -o shot.png`、`tap X Y`、`ui tree`、`crashlog`。见 [docs/EEDB.md](docs/EEDB.md) |

开发固件（带 EEDB 调试桥，`build-s31-dev/`，版本号带 `-dev`）用 `flash_all.py --dev` / `ota.py --dev` 构建和推送；不带 `--dev` 时工具拒绝推送 `-dev` 镜像。发布固件里没有 EEDB。

- 首次构建先按[固件 README](../README.md#构建与烧录) 准备签名密钥。发布版需先手动配置 `build-s31-v2/`。开发版加 `--dev` 时，工具会自动配置缺失的 `build-s31-dev/`。
- `flash_all.py` 和 `ota.py` 默认先增量构建，`--skip-build` 直接用已有产物。给 `ota.py` 指定镜像文件，或给 `flash_all.py` 指定 `--build-dir`，也会跳过构建。
- OTA 前打开“固件升级”。固件可通过 USB 或已配对的蓝牙接收镜像。素材推送打开“图片传输”，装应用前在“应用大厅”滑到末尾“添加”卡并点击，这两个入口均支持 USB 和 BLE。
- 首次蓝牙连接先在「设置 → 配对 → 开始配对」开启配对窗口，再运行 `python tools/cli/ota.py --transport ble --info --pair` 输入六位码。完成后回对应接收页发送。USB 传输无需配对。通道选择与故障排查见 [OTA 说明](docs/OTA_TRANSPORTS.md)。
- 每个脚本 `--help`（`assets.py` / `app.py` 不带参数）查看全部用法。

## 给轻应用输入文字

先打开支持输入的轻应用。传固件、图片或应用包之前，退出轻应用并打开对应接收页。

| 工具 | 表单字段（`text_prompt`） | 焦点输入框（`text_focus`） |
|---|---|---|
| `ble_input.py` | 按提示输入，密码字段隐藏输入字符。自动化测试可用 `--stdin-field N` 从私有管道读取一行 UTF-8 文本 | 启动时加 `--focus`，在吧唧上点选输入框 |
| `usb_input.py` | 输入 `N=文字` 后回车，N 是字段号 | 点选输入框后直接输入文字，回车提交 |

USB 工具读取普通标准输入，终端可能回显密码。`--text-only` 只关闭手柄功能。

## 常用示例

```powershell
# 新板 / 救砖：S31 按住 BOOT 上电后
python tools/cli/flash_all.py --port COM11 --before no-reset
# 日常升级固件
python tools/cli/ota.py
# Wave（S31 使用默认安装角，无需 --define）
python tools/cli/app.py build tinyrt-sdk/examples/wave_sim --install
# 查看 / 卸载已装应用
python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall --app-id wave-sim
# 推一张壁纸、一个动图
python tools/cli/assets.py push photo.png --name sunset
python tools/cli/assets.py push cat.gif --name cat
```

同名素材会追加。使用 `assets.py push --erase` 时，设备先清空全部素材，再逐项提交。中途断开不会恢复旧目录。

## 依赖

传输工具依赖 `tinyrt-sdk` 子模块。蓝牙需要 `bleak`，USB 需要 `pyserial`。Windows 配对还依赖 WinRT，安装命令见[环境准备](docs/APPS_TESTING.md#准备)。素材编码需要 Pillow 与 NumPy（当前 Python 没有时尝试用 ESP-IDF 的 Python）。烧录使用 ESP-IDF Python 里的 esptool。

`app.py build` 从环境变量 `ZIG` 或 `PATH` 查找 Zig，将 C 源码编译成 Wasm。打包 S31 AOT 默认使用 [SDK 内置 wamrc](../tinyrt-sdk/tools/toolchains/esp32s31/windows-x64/README.md)，SDK 核验其摘要。只安装现成的 `.trpkg` 无需编译工具链。

## 目录

| 目录 | 内容 |
|---|---|
| `cli/` | 五个对外入口 |
| `internal/` | BLE/USB 协议、OTA 与素材推送、EEGF 编码、应用安装器转接；由 `cli/` 调用 |
| `codegen/` | 构建期生成器（版本、TinyRT AOT profile，由 `components/svc/CMakeLists.txt` 调用）、仿真封面、字库生成 |
| `dev/` | `idf.cmd` 构建固件，`serial_capture.ps1` 复位并抓启动日志，`acc_emulator.py` 经 3.3V USB-UART 模拟 pogo 手柄（`--port COMx keys` 或 `--port COMx script`），`ble_input.py` 提供 [BLE 文本输入协议](../components/acc_proto/PROTOCOL.md#ble-gatt-传输) 的 PC 参考实现，`usb_input.py` 经 Type-C 数据线（[EEOT ACC](../components/acc_proto/PROTOCOL.md#usb-数据线eeot-acc)）发送手柄状态和文本 |
| `docs/` | 应用安装、OTA 通道、EEDB 说明 |
| `tests/` | 主机单元测试：`python -X utf8 -m unittest discover -s tools/tests -p "test_*.py"` |
| `../tests/host/` | 统一主机测试：`tests\host\run.cmd` |
| `simulator/` | Windows 桌面仿真替身 |

改 `components/ble_ota/include/ble_ota.h` 的协议常量时，同步改 `internal/ble_ota_proto.py`。
改 `components/acc_proto` 的帧或报文布局时，同步改 `internal/acc_proto.py`，两边测试共用的测试向量一起更新。

# tools

日常只需要 `cli/` 里的脚本，都在 `esp32/` 目录下运行。其余目录是它们的实现、构建时调用的生成器和测试。

| 要做的事 | 命令 |
|---|---|
| 全烧录（测试板，串口） | `python tools/cli/flash_all.py --port COM11 [--skip-build] [--assets build/assets.bin]` |
| 固件 OTA（BLE / USB / Wi-Fi） | `python tools/cli/ota.py [--skip-build] [--transport usb --port COM11] [--pair]` |
| USB 配网（固件升级页） | `python tools/cli/wifi.py --port COM9 --ssid "网络名"`，在提示中输入密码。用 `--forget` 清除。重新进入升级页生效。 |
| 素材（图片 / GIF） | `python tools/cli/assets.py push photo.png --name sunset` |
| 应用（打包 / 安装 / 管理） | `python tools/cli/app.py app.trpkg`、`python tools/cli/app.py build <应用目录> --install` |
| USB 调试（仅开发固件，类似 adb） | `python tools/cli/eedb.py screencap -o shot.png`、`tap X Y`、`ui tree`、`crashlog`。见 [docs/EEDB.md](docs/EEDB.md) |

开发固件（带 EEDB 调试桥，`build-s31-dev/`，版本号带 `-dev`）用 `flash_all.py --dev` / `ota.py --dev` 构建和推送；不带 `--dev` 时工具拒绝推送 `-dev` 镜像。发布固件里没有 EEDB。

- 默认目标板是 S31（`build-s31-v2/`）。`flash_all.py` 和 `ota.py` 默认先增量构建，`--skip-build` 直接用已有产物；构建目录需先按 [README](../README.md#构建与烧录) 配置过一次。
- OTA 前打开“固件升级”；素材推送打开“图片传输”。两页同时等待 USB 与 BLE，工具默认 auto；蓝牙首次使用先在 设置 → 蓝牙配对 完成配对。装应用前在“应用大厅”滑到末尾“添加”卡并点击。
- 首次蓝牙连接先在设置页开启配对，再运行 `python tools/cli/ota.py --transport ble --info --pair` 输入六位码。完成后回对应接收页发送。
- 每个脚本 `--help`（`assets.py` / `app.py` 不带参数）查看全部用法。

## 常用示例

```powershell
# 新板 / 救砖：S31 按住 BOOT 上电后
python tools/cli/flash_all.py --port COM11 --before no-reset
# 日常升级固件
python tools/cli/ota.py
# 同一局域网：通过 USB 自动获取一次性凭据，固件数据走 Wi-Fi
python tools/cli/ota.py --transport wifi --port COM9
# Wave（S31 使用默认安装角，无需 --define）
python tools/cli/app.py build tinyrt-sdk/examples/wave_sim --install
# 查看 / 卸载已装应用
python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall --app-id wave-sim
# 推一张壁纸、一个动图
python tools/cli/assets.py push photo.png --name sunset
python tools/cli/assets.py push cat.gif --name cat
```

## 依赖

蓝牙需要 `bleak`，USB 需要 `pyserial`；素材编码需要 Pillow 与 NumPy（当前 Python 没有时自动改用 ESP-IDF 的 Python）；烧录用 ESP-IDF Python 里的 esptool。应用 C 源码编译为 Wasm 需要本机 Zig 0.13 或兼容 Clang；将 Wasm 编译为 S31 AOT 默认使用 [SDK 内置 wamrc](../tinyrt-sdk/tools/toolchains/esp32s31/windows-x64/README.md)，SDK 核验其摘要。

## 目录

| 目录 | 内容 |
|---|---|
| `cli/` | 用户命令 |
| `internal/` | BLE/USB 协议、OTA 与素材推送、EEGF 编码、应用安装器转接；由 `cli/` 调用 |
| `codegen/` | 构建期生成器（版本、TinyRT AOT profile，由 `components/svc/CMakeLists.txt` 调用）、仿真封面、字库生成 |
| `dev/` | `idf.cmd`：ESP-IDF 构建入口（激活 EIM、UTF-8）；`serial_capture.ps1`：复位并抓启动日志；`acc_emulator.py`：经 3.3V USB-UART 模拟 pogo 手柄（`--port COMx keys|script`） |
| `docs/` | 应用安装、OTA 通道、EEDB 说明 |
| `tests/` | 主机单元测试：`python -X utf8 -m unittest discover -s tools/tests -p "test_*.py"` |
| `../tests/host/` | 统一主机测试：`tests\host\run.cmd` |
| `simulator/` | Windows 桌面仿真替身 |

改 `components/ble_ota/include/ble_ota.h` 的协议常量时，同步改 `internal/ble_ota_proto.py`。
改 `components/acc_proto` 的帧或报文布局时，同步改 `internal/acc_proto.py`，两边测试共用的测试向量一起更新。

# 应用大厅与应用安装

轻应用单独打包为 `.trpkg`。只要设备支持包要求的 ABI、API Level 和 AOT 配置，就能直接安装或更新应用，无需重刷固件。应用版本由 `app.json` 的 `version` 指定。开发应用见 [SDK README](../../tinyrt-sdk/README.md)。本文命令从 `esp32/` 运行。

## 准备

使用 Python 3.10+。安装现成的包需要 SDK 子模块，以及所用通道的依赖（USB 用 `pyserial`，BLE 用 `bleak`）。安装依赖和运行脚本使用同一个解释器。

```powershell
git submodule update --init --recursive
python -m pip install bleak pyserial
# Windows 下通过 BLE 配对
python -m pip install winrt-Windows.Devices.Bluetooth winrt-Windows.Devices.Enumeration
```

从源码构建示例还要安装 [SDK 依赖](../../tinyrt-sdk/requirements.txt)，将 Zig 加入 PATH 或用环境变量 `ZIG` 指定可执行文件。`app.py build` 默认打包 S31 AOT，去掉 `--install` 可只构建。

```powershell
python -m pip install -r tinyrt-sdk/requirements.txt
python -X utf8 tools/cli/app.py build tinyrt-sdk/examples/flappy --install
```

## 安装

1. 首次使用 BLE 时，先在「设置 → 配对」点「开始配对」，运行 `python tools/cli/ota.py --transport ble --info --pair`，输入屏幕上的六位码。USB 跳过这一步。
2. 进入「应用大厅」，滑到末尾点「+ 添加」，保持等待页。固件升级页不接受应用包。
3. 运行下方安装命令，或在 `build --install` 的提示处按回车。默认优先 USB，多台设备用 `--port` 指定 USB 串口或用 `--address` 指定 BLE 地址。`--scan` 只扫描 BLE。

```powershell
python -X utf8 tools/cli/app.py "path/to/my-app.trpkg"
python -X utf8 tools/cli/app.py "path/to/my-app.trpkg" --transport usb --port COM12
python -X utf8 tools/cli/app.py --scan
python -X utf8 tools/cli/app.py "path/to/my-app.trpkg" --address AA:BB:CC:DD:EE:FF
```

进度到 100% 只表示字节传完。设备校验包并提交目录后，工具用 `QUERY` 核对 `app_id`、版本、整包 SHA-256 和大小。终端显示 `installed` 表示安装完成，`already-installed` 表示已存在相同的包。USB 输出中文提示和结果，BLE 在 JSON 的 `result` 字段中返回结果。

等待连接时不计时。进入接收或校验阶段后，页面连续 45 秒没有进展会报超时。USB 开始安装时需要擦除暂存区，首批数据到达前页面最多等 120 秒。点「取消」或短按 KEY 可关闭窗口。

成功页等到 USB 收到 `RESULT_ACK`，或 BLE 客户端查询成功并断开后，自动返回大厅。确认丢失时，页面留出两分钟供重连查询，BLE 仍需等断连。

## 覆盖规则

设备检查包的完整性、权限和兼容性，不通过 `key_id` 或签名认证应用作者。安装前请确认来源，尤其是同一 `app_id` 的替换包，它能沿用原应用的存档。

| 情形 | 结果 |
|---|---|
| 完全相同的包 | `already-installed`，不重写、不新增卡片 |
| 同 app_id 的不同包（升级、同版本重编译、降级） | 直接替换旧包，保留存档 |
| 卸载 | 目录移除，存档一并清除，重装从新存档开始 |
| 隔离的损坏包 | 重新发送相同的原包可修复并保留存档；隔离项仍占容量 |

## 查询与卸载

`app.py manage` 通过 BLE 工作。已配对的电脑可在设备停留于「应用大厅」时查询。此时发起安装或卸载，需在 15 秒内点设备上的确认按钮。若已主动点「+ 添加」打开接收窗口，安装和 BLE 卸载会直接执行。

```powershell
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF quarantine
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF storage
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF device
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF runtime
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF info --app-id flappy
```

`list` 显示通过校验的应用，`quarantine` 列出已隔离的损坏包。排查兼容问题时，按以下顺序看结果。

| 命令 | 看什么 |
|---|---|
| `device` | 设备的 `abi` 必须匹配，`api_level` 至少达到包的 `min_api_level`。例如附近直连要求 Level 13 和 `PEER` 权限。 |
| `runtime` | 对照 [AOT 配置](../../components/svc/TINYRT_PROFILE.md) 检查目标、格式和完整 `compat_id`。缺少 AOT 或不匹配时，用匹配的 SDK 重新打包。 |
| `info --app-id …` | S31 可运行的包应显示 `selected_backend=2`（AOT）和 `fallback_reason=0`。固件升级后，已有包若只能回退到 Wasm，大厅会显示「需要更新」。 |

卸载会同时清除该应用的存档。先核对 `app_id`，再执行卸载命令。

```powershell
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall --app-id flappy
```

手机和第三方客户端的协议见 [BLE 协议](../../components/ble_ota/BLE_PROTOCOL.md) 与 [包规格](../../tinyrt/specs/package.md#ble-协商合同)，可复用 [SDK 客户端](../../tinyrt-sdk/protocol/client.py) 的校验逻辑。

## 更换配对设备

在「设置 → 配对」点「解除配对」并确认，已安装的应用和存档会保留。在旧电脑或手机的蓝牙设置中移除旧绑定。回到设备点「开始配对」，在两分钟内用新设备发起配对并输入六位码。

## 常见失败

| 现象 | 处理 |
|---|---|
| 找不到设备 | USB 确认设备停在添加页，关闭占用串口的监视器。BLE 确认电脑蓝牙已开，再用 `--scan` 扫描 |
| 找不到 SDK | 初始化子模块。`apps_push.py` 依赖 `tinyrt_push.py` 与 SDK 安装器，不能单独拷走 |
| 配对失败或没有 PIN | 已绑定设备只接受原绑定端。更换电脑或手机时按上一节解除配对 |
| `NO_SPACE` | 用 `storage` 看剩余名额和 `largest_free_bytes`。更新时旧包仍占空间，需另有能放下新包的连续空闲区。优先释放其他空间，卸载原应用会丢失存档 |
| 校验失败 | 先用 SDK 的 `validate` 检查包结构和摘要，再对照设备核对 ABI、导入函数、内存声明和 AOT 兼容 ID |
| 传输中断或到 100% 后结果不明 | 保留原包，重新打开添加页重试。工具先用 `QUERY` 查询安装结果，尚未提交的包会从头发送 |

## 存储边界

| 内容 | 当前实现 |
|---|---|
| 包库 | 分区大小见 [固件 README](../../README.md#flash-分区)，含两个 4 KiB 目录扇区。最多 16 项，包按 4 KiB 对齐分配连续空间，不自动整理 |
| 更新 | 写入并校验另一段连续空闲区后再提交目录，旧包保留到提交成功 |
| 应用状态 | 所有应用共用 64 KiB 的 `app_data` NVS 分区，按 `app_id` 隔离。声明 `STORAGE` 后，Level 1～3 有 16 个 i32 槽位，Level 4 起有 24 个。另有一块二进制存档，Level 4 上限 2 KiB，Level 5 起上限 8 KiB，实际可写大小受分区余量限制 |
| 文件 | `asset_read` 只能读取当前包内的资源，每次最多 4096 字节。应用没有通用文件系统接口 |

KV 和二进制存档先写入 RAM。普通保存间隔至少五秒，正常退出时强制提交，应用崩溃会丢失尚未写入 NVS 的更改。详见 [host-protection](../../tinyrt/specs/host-protection.md)。

## 验证

- **退出与存档**　运行应用后修改存档，返回大厅再打开核对。默认从左右边缘向内滑返回。Level 12 起，应用可用 `input_events` 接管边缘触摸，此时检查菜单里的 `app_exit()` 和长按用户键两种退出方式。见 [输入指南](../../tinyrt-sdk/docs/guides/input.md)。
- **附近直连**　在两台设备上运行同一 `app_id` 的应用，确认双方处于同一信道并能互相收发。`peer_open` 返回 0 时射频仍可能在启动，需实际检查 `peer_send` 和 `peer_recv` 的结果。见 [联网与附近直连](../../tinyrt-sdk/docs/guides/network.md)。

`tests/host/svc/apps` 覆盖接收窗口与服务所有权，`tests/host/ble` 覆盖 BLE 停止与清理，`tests/host/ui` 覆盖大厅页面。主机测试替换了射频和存储服务，实机传输与存档需单独验证。开发固件可用 [EEDB](EEDB.md) 注入触摸和按键、截屏、读控件树。应用包仍走真实传输，发布固件不含 EEDB。

`CONFIG_TINYRT_PERFORMANCE` 默认关闭，只在专用验证构建开启。它统计应用回调耗时与帧数，无法据此计算屏幕实际刷新率。

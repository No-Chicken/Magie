# 应用大厅与应用安装

固件、SDK 与 TinyRT 版本分别以各仓 `VERSION` 为准，应用版本以 `app.json.version` 为准。应用编译为独立的 `.trpkg` 包，不编入固件；同一 ABI 与能力范围内新增或更新应用无需重刷固件。写应用见 [SDK README](../../tinyrt-sdk/README.md)，命令从 `esp32/` 运行。

## 准备

需要 Python 3.10+。BLE 需要 `bleak`，USB 需要 `pyserial`；安装依赖和运行脚本必须用同一个解释器。

```powershell
git submodule update --init --recursive
python -m pip install bleak pyserial
```

S31 在安装时拒绝缺少 AOT、目标不符或兼容世代不匹配的应用。升级固件后，已有包若不匹配，大厅显示“需要更新”。

```powershell
python tools/cli/app.py build tinyrt-sdk/examples/flappy --install
```

## 安装

1. 设备进入「应用大厅」，滑到末尾「添加」卡并点击，保持等待页。固件升级页不接受应用包。
2. 在电脑运行安装命令。工具默认 auto，优先 USB；只有一台设备时自动选择，多台时要求指定地址或串口。
3. 蓝牙首次使用先在 设置 → 蓝牙配对 开启配对，运行 `python tools/cli/ota.py --transport ble --info --pair` 输入屏幕六位码，再回到添加页。USB 无需配对。
4. 等待终端输出 `"result": "installed"` 或 `"result": "already-installed"`。进度 100% 只代表字节传完，设备还要校验包结构、ABI、Wasm 与目录，工具再用 QUERY 核对完整身份。

```powershell
python -X utf8 tools/cli/app.py "path/to/my-app.trpkg"
python -X utf8 tools/cli/app.py "path/to/my-app.trpkg" --transport usb --port COM12
python -X utf8 tools/cli/app.py --scan
python -X utf8 tools/cli/app.py "path/to/my-app.trpkg" --address AA:BB:CC:DD:EE:FF
```

对外统一用 `.trpkg` 后缀。工具检查真实包内容，不能把 `.wasm` 或固件 `.bin` 改名冒充。

接收页始终等待；实际传输连续 45 秒没有进展才超时。取消或 KEY 短按关闭窗口，关闭失败留页重试。安装成功后，工具完成 QUERY 确认才返回大厅；BLE 还要等客户端断连。FINISH 回复丢失时，成功页保留最多两分钟供重连查询。

## 覆盖规则

设备不校验应用来源：key_id、签名和 app_id 命名空间都不影响安装。谁能装由 BLE 配对和设备屏幕确认决定，商店上架什么由网站审核和 app_id 归属决定。

| 情形 | 结果 |
|---|---|
| 完全相同的包 | `already-installed`，不重写、不新增卡片 |
| 同 app_id 的不同包（升级、同版本重编译、降级） | 直接替换旧包，保留存档 |
| 卸载 | 目录移除，存档一并清除，重装从新存档开始 |
| 隔离的损坏包 | 重新发送相同的原包可修复并保留存档；隔离项仍占容量 |

## 查询与卸载

先在设备上进入添加页。高级入口默认不发起配对，首次使用加 `--pair`。

```powershell
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF quarantine
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF storage
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF runtime
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF info --app-id demo.sky-hop
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall --app-id demo.sky-hop
```

`list` 只显示健康应用。当前 S31 要求 `info` 的 `selected_backend=2`（AOT）、`fallback_reason=0`；缺少 AOT、目标或兼容世代不匹配时拒绝运行。协议保留其他后端和回退原因字段供通用宿主诊断。安装成功后仍需查询实际后端。

手机和第三方客户端的协议见 [BLE 协议](../../components/ble_ota/BLE_PROTOCOL.md) 与 [包规格](../../tinyrt/specs/package.md#ble-协商合同)，可复用 [SDK 客户端](../../tinyrt-sdk/protocol/client.py) 的校验逻辑。

## 更换配对设备

设备进入配对页，点「重配对」并在提示中确认。确认后设备删除旧 BLE 对端记录并开放两分钟配对窗口，应用和存档保留；传输或校验期间不能执行。随后在旧电脑或手机的系统蓝牙设置里移除旧绑定，再重新配对。入口只在设备本地，没有远程解除绑定指令；不要为此擦空 NVS。

## 常见失败

| 现象 | 处理 |
|---|---|
| 找不到设备 | 确认电脑蓝牙已开、设备停在添加页，然后重新扫描 |
| 找不到 SDK | 初始化子模块；`apps_push.py` 依赖 `tinyrt_push.py` 与 SDK 安装器，不能单独拷走 |
| 配对失败或没有 PIN | 已绑定设备只接受原绑定端，按上一节重配对 |
| `NO_SPACE` | 用 `storage` 看总空闲和最大连续空闲。更新需要另一段同样大小的连续空闲区，碎片不能合并；超过数据区一半的包要先卸载再装 |
| 校验失败 | 检查包摘要、ABI、导入函数、内存声明和 AOT 兼容 ID。SDK 的 `validate` 只检查包信封 |
| 传输中断 | 保留原包，重新打开添加页重试；不支持跨连接续传，工具会先查询是否其实已提交 |
| 已到 100% 但结果不明 | 以最终 QUERY 为准，不凭进度条判断 |

## 存储边界

| 内容 | 当前实现 |
|---|---|
| 包库 | 分区大小见 [固件 README](../../README.md#flash-分区)，含两个 4 KiB 目录扇区；最多 16 项，无单独单包上限，以 4 KiB 对齐的连续区间分配，不自动整理 |
| 更新 | 写入并校验另一段连续空闲区后再提交目录，旧包保留到提交成功 |
| 应用状态 | 独立 64 KiB NVS，按 app ID 隔离；Level 1～3 为 16 个 i32，Level 4 为 24 个 i32 和 2 KiB 二进制存档；更新保留，卸载清除 |
| 文件 | 没有通用文件系统；`asset_read` 只读当前包的 resources，每次最多 4096 字节 |

KV 变化先留在实例 RAM，普通保存按全局五秒合并，正常退出强制提交，故障实例丢弃未保存的 RAM。详见 [host-protection](../../tinyrt/specs/host-protection.md)。

## 验证

`tests/host/svc/apps` 覆盖接收窗口与服务所有权，`tests/host/ble` 覆盖 BLE 停止与清理，`tests/host/ui` 覆盖大厅页面。主机测试替换射频和存储服务，不代表硬件验收。开发固件可用 [EEDB](EEDB.md) 注入触摸和按键、截屏、读控件树，应用字节仍走真实传输；发布固件不含 EEDB。

`CONFIG_TINYRT_PERFORMANCE` 默认关闭，只在专用验证构建开启；其回调耗时与帧计数不能当作屏幕整机 FPS。

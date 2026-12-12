# 固件 BLE/USB 升级、版本与容量

发布版和开发版均可通过 USB 或已配对的 BLE 接收文件。USB 无需配对。先在吧唧上打开对应的接收页，再从 `esp32/` 运行发送命令。

| 要传的文件 | 设备入口 | 接收条件 |
|---|---|---|
| 签名固件 `.bin` | 固件升级 | 检测到电量低于 15% 时，即使正在充电也不会启动接收服务。充至 15% 后重新进入 |
| 图片 / GIF | 图片传输 | 电脑端先编码为 EEGF bank |
| 轻应用 `.trpkg` | 应用大厅 → 添加应用 | 包的 ABI、API Level 和 AOT 配置须与设备兼容 |

首先取得接收权的通道独占本次会话，USB 接收期间暂停 BLE 广播。固件和图片传输失败后可点重试，安装失败则回大厅重新添加。素材批量推送逐项提交，中途停止时已提交项保留。

## 操作

蓝牙只保存一个配对设备。首次使用在「设置 → 配对 → 开始配对」开启 120 秒窗口。更换手机或电脑时，先在吧唧上点「解除配对」并确认，再点「开始配对」。若对端仍有旧记录，先在其系统蓝牙设置里删除。

```powershell
# 设置中的配对窗口已打开；首次输入屏幕六位码
python tools/cli/ota.py --transport ble --info --pair
# 回到固件升级页，用已配对的蓝牙升级
python tools/cli/ota.py build-s31-v2/magie.bin --transport ble --address AA:BB:CC:DD:EE:FF
# 在固件升级页通过 USB 发送正式镜像
python tools/cli/ota.py build-s31-v2/magie.bin --transport usb --port COM12
# 图片传输页
python tools/cli/assets.py push photo.png --transport usb --port COM12
# 应用大厅 → 添加（包需匹配目标板）
python tools/cli/app.py path/to/app.trpkg --transport usb --port COM12
```

默认 `--transport auto` 先按 VID/PID 找 USB 串口，再用 `INFO` 确认设备。找不到响应的 USB 设备时才转向 BLE。多台设备用 `--port` 选 USB 或 `--address` 选 BLE。开始发送后失败不会自动切换通道。请先关闭占用串口的监视器或输入工具。

USB 在接收页打开时才应答传输请求。前台轻应用只启用[有线输入](../../components/acc_proto/PROTOCOL.md#usb-数据线eeot-acc)时，设备应答 EEOT 的 `ACC=11`，此时 `--info` 可能超时。若接收页已启用且有线输入会话仍活跃，`START` 返回 `0x107`。先退出轻应用，再打开对应的接收页。

接收页可以一直等待连接。蓝牙开始接收固件或素材后，连续 45 秒没有数据进展会中止本次接收。收到超过当前块历史最大长度的数据，或成功校验并写入非空块，都会重新计时。USB 仍按本次传输的最后一次成功请求计时，超过 45 秒会中止。USB 半帧超时只丢弃未完成的帧，发送端可按原 session 和 offset 重试。USB 连续断开且无数据达 1 秒才清理会话。固件成功后 5 秒自动重启；镜像不完整或验签失败不切换启动槽。

USB 安装器用 `MANAGEMENT=9` 发送安装所需的[管理命令](../../components/ble_ota/BLE_PROTOCOL.md#tinyrt-管理协议-v1)。设备仅在应用接收窗口处理 `HELLO`、`QUERY`、`PREPARE`、`STORAGE`、`RUNTIME_INFO`、`LAST_CRASH` 和 `PREPARE_PERMISSIONS`。安装器收到并核对 `QUERY` 返回的身份后，发送 `RESULT_ACK=10`（72 字节身份及大小）。设备仅接受当前成功会话的匹配确认，随后允许自动返回。若 `QUERY` 回复丢失，设备保留重查窗口。

## OTA 验签和排查

设备使用当前运行固件签名块里的公钥验证新固件。跨机器构建时使用同一把可信私钥，发送签名后的 `magie.bin`，并确认目标芯片、OTA 槽容量和设备分区布局兼容。开发版镜像用 `ota.py --dev`。

- `0x1503`（`ESP_ERR_OTA_VALIDATE_FAILED`）表示镜像校验失败。检查镜像格式、完整性和签名。
- `0x1502`（`ESP_ERR_OTA_SELECT_INFO_INVALID`）表示 OTA 启动选择信息无效。

在 ESP-IDF 环境中运行 `python -m espsecure signature-info-v2 <固件.bin>`，比较设备当前固件与待升级固件的 `Public key digest for block 0`。两个签名公钥摘要不同会导致 OTA 验签失败。此命令只需要签好的固件。

独立开发板换钥时，使用 [USB 首次烧录流程](../../README.md#构建与烧录) 启动新密钥签名的固件，再用同一把密钥签名后续 OTA 镜像。

## 设备模块版本

固件版本单源 `esp32/VERSION`，TinyRT 为 `esp32/tinyrt/VERSION`，SDK 为 `esp32/tinyrt-sdk/VERSION`。ESP-IDF / LVGL 取实际构建依赖版本，只供 API 查询，不在用户版本页展示。

BLE 管理命令 `GET_DEVICE_INFO=0x1E` 和 USB EEOT 帧 `INFO=7` 返回相同的 [schema 1 JSON](../../components/svc/system/svc_device_info.c)。BLE 连接须通过认证。

| 字段 | 用途 |
|---|---|
| `firmware`、`tinyrt`、`sdk`、`esp_idf`、`lvgl` | 各模块版本 |
| `abi`、`api_level` | 安装器检查包的 ABI 是否一致、所需 API Level 是否超出设备支持范围 |
| `build` | ELF 摘要前 16 个十六进制字符 |
| `transports` | 支持的传输通道（`ble`、`usb`） |
| `perm` | 值为 1 时支持用 `PREPARE_PERMISSIONS` 声明应用权限 |
| `eedb` | 仅开发版返回 `true`，发布版省略 |

```powershell
# 查询，不发送镜像；已绑定的 BLE 电脑可省略 --pair
python tools/cli/ota.py --transport ble --info --pair
python tools/cli/ota.py --transport usb --port COM12 --info
```

## 容量

分区布局见 [固件 README](../../README.md#flash-分区)，来源是 `partitions/*.csv`。固件大小和余量须用对应目标的签名镜像计算；签名填充按对齐单位增长，代码减少量不一定等于镜像减少量。

素材目录最多 16 项。通过 BLE / USB 追加的 bank 需要按 4 KiB 扇区对齐的连续空间，删除后可能产生碎片。整包烧录的素材镜像采用 64 字节对齐，详见[素材目录](../../components/asset_store/README.md)。应用包的容量规则见[应用大厅](APPS_TESTING.md#存储边界)。

## 分区迁移

普通 BLE/USB OTA 只更新应用槽与启动选择。跨布局迁移前先通过 USB 保存完整 16 MiB 备份（含绑定与存档，留在本地），核对分区与已有数据边界。需要时搬移数据，再进入 ROM 下载模式写入匹配的新分区表和固件。参考 [ESP-IDF OTA 文档](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s31/api-reference/system/ota.html)。

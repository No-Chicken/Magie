# 固件升级、版本与容量

菜单按「设置 → 固件升级 → 图片传输 → 应用大厅」排列。三个接收页同时开放 BLE 与 USB，无需选择介质：固件升级只收签名 `.bin`，图片传输只收图片 / GIF / 资源，应用大厅的添加页只收应用包。错误类型直接拒绝。

已配网的设备可在固件升级页通过物理 USB 命令切换到局域网接收，切换时释放蓝牙。默认窗口中 USB 或 BLE 先取得接收权，传输开始后锁定该通道。失败后点重试可回到默认窗口，应用安装则返回大厅重新添加。取消或离页关闭会话。USB 的会话 token、偏移和 CRC 拒绝旧请求及冲突数据，重复块不重复写入。素材批量推送允许当前发送方连续提交。

## 操作

蓝牙只保存一个配对设备。首次使用先在 设置 → 蓝牙配对 → 开始配对 开启 120 秒窗口；更换设备点「重配对」并在设备上确认。设备清除配对后，若对端仍有旧记录，先在对端系统蓝牙设置删除。

```powershell
# 设置中的配对窗口已打开；首次输入屏幕六位码
python tools/cli/ota.py --transport ble --info --pair
# 回到固件升级页：默认 auto，识别到支持协议的 USB 设备就走 USB，否则 BLE
python tools/cli/ota.py build-s31-v2/magie.bin
python tools/cli/ota.py build-s31-v2/magie.bin --transport usb --port COM12
python tools/cli/ota.py build-s31-v2/magie.bin --transport ble --address AA:BB:CC:DD:EE:FF
# 图片传输页
python tools/cli/assets.py push photo.png --transport usb --port COM12
# 应用大厅 → 添加（包需匹配目标板）
python tools/cli/app.py path/to/app.trpkg --transport usb --port COM12
```

S31 客户版镜像位于 `build-s31-v2/magie.bin`。auto 根据 VID/PID 和设备 INFO 协议响应识别；多台设备用 `--port` 或 `--address` 指定。开始发送后失败不会自动切到另一介质。普通日志可与 USB 协议共存，但串口不能被监视器占用。

接收页一直等待，传输会话连续 45 秒没有成功请求才中止。USB 半帧超时只丢弃未完成的帧，不清空已提交进度，发送端可按原 session 和 offset 重试。USB 连续断开且无数据达 1 秒才清理会话。固件成功后 5 秒自动重启；镜像不完整或验签失败不切换启动槽。

USB MANAGEMENT=9 携带管理操作码及负载；安装器收到并核对完整 QUERY 身份后，发送 RESULT_ACK=10（72 字节身份及大小）。设备仅接受当前成功会话的匹配确认，随后允许自动返回；QUERY 回复丢失时保留重查窗口。

## Wi-Fi 固件升级

首次配网时把设备接入 USB 并打开「固件升级」，保存 2.4 GHz 网络名称和密码。电脑连到同一局域网，然后运行升级命令。工具通过 USB 获取本次接收地址与密钥，再经 Wi-Fi 发送签名固件。

```powershell
python tools/cli/wifi.py --port COM12 --ssid "My network"
python tools/cli/ota.py build-s31-v2/magie.bin --transport wifi --port COM12
```

要在另一台电脑上传时，运行 `python tools/cli/wifi.py --port COM12 --offer` 获取地址和 64 位十六进制密钥，随后可拔掉 USB。在局域网发送端使用 `ota.py <镜像> --transport wifi --host <地址>` 并在提示中输入密钥。退出升级页会关闭本次授权。等待网络 30 秒仍未取得地址或监听失败时，工具显示错误；检查网络并重新进入升级页再发送。清除配置可用 `wifi.py --port COM12 --forget`。

USB 的 `EEOT WIFI_OFFER=12` 接受空请求，仅在空闲固件升级页生效。响应以 4 字节小端状态码开头。`0x10C` 表示等待网络，可继续轮询。成功响应另带 16 字节 NUL 填充的 ASCII IPv4 地址与 32 字节随机密钥。同一接收窗口重复查询返回同一凭据。

固件接收端监听设备 STA 地址的 TCP 3232，仅提供签名固件上传。镜像在局域网内明文传输。客户端发送 `EEW1`、4 字节大端长度、32 字节镜像 SHA-256，再附上使用本次密钥覆盖前 40 字节的 HMAC-SHA256。设备核验 HMAC 并取得会话后返回 4 字节大端状态码，0 表示可以发送原始固件。头部限时 3 秒，固件每 4 KiB 限时 45 秒。设备核对整个镜像摘要、完成 ESP-IDF 签名验证并切换启动槽后，返回状态 0 和 32 字节 HMAC 回执。回执覆盖 `EEOK`、原长度和原摘要。出错时只返回错误状态，断连后重新进入升级页或点重试再发送。

## OTA 验签和排查

设备使用当前运行固件签名块里的公钥验证新固件。跨机器构建时使用同一把可信私钥，发送签名后的 `magie.bin`，并确认目标芯片、OTA 槽容量和设备分区布局兼容。开发版镜像用 `ota.py --dev`。

- `0x1503`（`ESP_ERR_OTA_VALIDATE_FAILED`）表示镜像校验失败。检查镜像格式、完整性和签名。
- `0x1502`（`ESP_ERR_OTA_SELECT_INFO_INVALID`）表示 OTA 启动选择信息无效。

在 ESP-IDF 环境中运行 `python -m espsecure signature-info-v2 <固件.bin>`，比较设备当前固件与待升级固件的 `Public key digest for block 0`。两个签名公钥摘要不同会导致 OTA 验签失败。此命令只需要签好的固件。

独立开发板换钥时，使用 [USB 首次烧录流程](../../README.md#构建与烧录) 启动新密钥签名的固件，再用同一把密钥签名后续 OTA 镜像。

## 设备模块版本

固件版本单源 `esp32/VERSION`，TinyRT 为 `esp32/tinyrt/VERSION`，SDK 为 `esp32/tinyrt-sdk/VERSION`。ESP-IDF / LVGL 取实际构建依赖版本，只供 API 查询，不在用户版本页展示。

UI 与传输命令共用 `svc_device_info_get()` / `svc_device_info_json()`，返回 schema 1 JSON，字段为 `firmware`、`tinyrt`、`sdk`、`esp_idf`、`lvgl`、`build`、`transports`。`build` 是 ELF 摘要前 16 个十六进制字符。BLE 管理命令 `GET_DEVICE_INFO=0x1e`；USB `EEOT` 帧 `INFO=7`。设备开放接收入口后可查询，BLE 要求认证。

```powershell
# 查询，不发送镜像；已绑定的 BLE 电脑可省略 --pair
python tools/cli/ota.py --transport ble --info --pair
python tools/cli/ota.py --transport usb --port COM12 --info
```

## 容量

分区布局见 [固件 README](../../README.md#flash-分区)，来源是 `partitions/*.csv`。固件大小和余量须用对应目标的签名镜像计算；签名填充按对齐单位增长，代码减少量不一定等于镜像减少量。

素材区实际占用以编码 bank 大小为准，每项按 4 KiB 分配，目录最多 16 项，删除后可能产生碎片。应用包的容量规则见 [应用大厅](APPS_TESTING.md#存储边界)。

## 分区迁移

普通 OTA 只更新应用槽与启动选择。跨布局迁移前先通过 USB 保存完整 16 MiB 备份（含绑定与存档，留在本地），核对分区与已有数据边界。需要时搬移数据，再进入 ROM 下载模式写入匹配的新分区表和固件。参考 [ESP-IDF OTA 文档](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s31/api-reference/system/ota.html)。

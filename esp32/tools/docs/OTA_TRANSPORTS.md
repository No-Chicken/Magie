# 固件 BLE/USB 升级、版本与容量


菜单按“设置 → 固件升级 → 图片传输 → 应用大厅”排列。三个接收页同时开放 BLE 与 USB，无需选择介质：固件升级只收签名 `.bin`，图片传输只收图片/GIF/资源，应用大厅的添加页只收签名应用包。错误类型直接拒绝。

首先取得接收权的通道独占本次会话；USB 接收期间暂停 BLE 广播，已有蓝牙连接不能抢占。成功页保留结果，失败后点重试（应用返回大厅重新添加）；取消或离页关闭会话。重新打开恢复双通道待命。会话 token、偏移和 CRC 拒绝旧请求及冲突数据，重复块不重复写入。素材批量推送允许当前发送方连续提交。

## 操作

蓝牙只保存一个配对设备。首次使用先在 设置 → 蓝牙配对 → 开始配对 开启 120 秒窗口；更换设备点“重配对”并在设备上确认。电脑可用以下只配对/查询命令，完成后返回对应接收页，再执行发送命令。手机按其客户端配对流程操作。设备清除配对后，如果对端仍有旧记录，先在对端系统蓝牙设置删除旧记录。

```powershell
# 设置中的配对窗口已打开；首次输入屏幕六位码
python tools/cli/ota.py --transport ble --info --pair
# 回到固件升级页：默认 auto，识别到支持协议的 USB 设备就走 USB，否则 BLE
python tools/cli/ota.py build-s31-v2/eebadge.bin
python tools/cli/ota.py build-s31-v2/eebadge.bin --transport usb --port COM12
python tools/cli/ota.py build-s31-v2/eebadge.bin --transport ble --address AA:BB:CC:DD:EE:FF
# 图片传输页
python tools/cli/assets.py push photo.png --transport usb --port COM12
# 应用大厅 → 添加（签名包需匹配目标板）
python tools/cli/app.py path/to/app.trpkg --transport usb --port COM12
```

S3 使用 `build/eebadge.bin`，S31 使用 `build-s31-v2/eebadge.bin`，不可混用。USB 需要 pyserial，BLE 需要 bleak。auto 根据 VID/PID 和设备 INFO 协议响应识别；多台设备用 `--port` 或 `--address` 指定。开始发送后失败不会自动切到另一介质。普通日志可与 USB 协议共存，但串口不能被监视器占用。

接收页主标题提示等待发送对应内容；小字区分未配对、已配对等待连接和已认证连接。未配对显示“配对”，已配对显示“重配对”，均跳转设置中的配对页。USB 不需要配对。接收页一直等待，传输会话连续 45 秒没有成功请求才中止。USB 半帧超时只丢弃未完成的帧，不清空已提交进度，发送端可按原 session 和 offset 重试。USB 连续断开且无数据达 1 秒才清理会话，短暂连接检测波动不会中止接收。进度、100% 和成功结果保留；固件成功后 5 秒自动重启。镜像不完整或验签失败不切换启动槽。

USB MANAGEMENT=9 携带管理操作码及负载；安装器收到并核对完整 QUERY 身份后，发送 RESULT_ACK=10（72 字节身份及大小）。设备仅接受当前成功会话的匹配确认，随后允许自动返回；QUERY 回复丢失时保留重查窗口。

## 设备模块版本

固件版本单源 `esp32/VERSION`，TinyRT 为 `esp32/tinyrt/VERSION`，SDK 为 `esp32/tinyrt-sdk/VERSION`。ESP-IDF/LVGL 取实际构建依赖版本，仅供开发者 API 查询，不在用户版本页展示。Settings 版本信息行下方显示固件版本，点击查看固件、TinyRT、SDK 三项，不列游戏子应用。

生产 UI 与传输命令共用 `svc_device_info_get()` / `svc_device_info_json()`，返回 schema 1 JSON，字段为 `firmware`、`tinyrt`、`sdk`、`esp_idf`、`lvgl`、`build`、`transports`。SDK 表示该设备固件构建绑定的 SDK；`build` 是 ELF 摘要前 16 个十六进制字符。BLE 管理命令 `GET_DEVICE_INFO=0x1e`；USB `EEOT` 帧 `INFO=7`。设备开放相应接收入口后可查询，BLE 仍要求认证。

```powershell
# 查询，不发送镜像；已绑定的 BLE 电脑可省略 --pair
python tools/cli/ota.py --transport ble --info --pair
python tools/cli/ota.py --transport usb --port COM12 --info
```

## 容量

两款板均为 16 MiB Flash，素材均为 5 MiB、应用 NVS 均为 64 KiB；目标布局不同：

| 目标 | ota_0 / ota_1 偏移 | 每槽 | storage 偏移 | 包库偏移 / 大小 |
|---|---|---|---|---|
| S3 V1 | 0x10000 / 0x310000 | 3 MiB | 0x610000 | 0xB10000 / 4992 KiB |
| S31 V2 | 0x10000 / 0x390000 | 3.5 MiB | 0x710000 | 0xC10000 / 3968 KiB |

来源为 `partitions/partitions_16mb.csv` 和 `partitions/partitions_16mb_s31.csv`。包库各含 8 KiB 目录。固件大小和余量须使用对应目标的签名镜像计算。签名填充按对齐单位增长，因此代码减少量不一定等于最终镜像减少量。

字库保留原未压缩格式和用户导出的原图标；固件采用 `-Os`、静默断言格式和 Log V2，并保留验签与回滚。字库外置仍需设计与固件版本绑定、缺失恢复及回滚；当前未采用。

## 图片、GIF、游戏包容量

素材容量为 5 MiB，实际占用以编码 bank 大小为准。每项按 4 KiB 分配，公共素材目录最多 16 项；删除后可能产生碎片。

当前游戏为 Bird 与 Wave，包大小应从 ZIP 中的 `.trpkg` 或设备目录查询。单包上限 2 MiB，最多 16 项。原子更新同时保留新旧包，必须有足够连续空闲区；S31 的 3960 KiB 数据区放不下两个完整 2 MiB 包，最大包更新不能仅凭总容量保证。

## 布局与迁移

S3 使用 3 MiB 双槽，S31 使用 3.5 MiB 双槽；升级 `.bin` 无需修改分区表或搬移素材、包、NVS。系统 NVS 位于 0x9000，应用 NVS 位于 0xFF0000。跨布局迁移没有现成工具：必须先 USB 读取完整 16 MiB 备份（含绑定与存档，留在本地），核验实际分区表与素材 / 包目录边界后再搬移数据。

普通 BLE/USB `.bin` 协议不能迁移分区。未来迁移固件本身必须装得进旧槽；分区表、bootloader 和数据搬移均需考虑断电恢复，不执行整片擦除。正式发布前设置构建大小门槛，USB 备份/恢复作为失败兜底。参考 [ESP-IDF OTA 文档](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)。

## 验证

主机：`tests/host/run.cmd`、`python -m unittest discover -s tools/tests -p test_ota_transports.py`、BLE 配对回归。Windows 仿真截图包含 设置、配对、双通道等待与版本详情页；仿真不能替代硬件验签、断连与重启测试。


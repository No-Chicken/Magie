# BLE/USB 固件升级与设备版本 Implementation Plan

## 最终范围及执行状态（2026-10-03）

用户取消 Wi-Fi；最终仅 BLE、USB，两项 Settings 选择使用稳定编号 BLE=0、USB=2，旧编号 1 回退 BLE。新增 USB 首版只传签名固件 `.bin`，应用包与素材维持现有 BLE。保留原双 3 MiB 槽、5 MiB 素材和 0x4E0000 包库，最终签名镜像 0x2A1000、每槽余 380 KiB。

设备版本共用 `svc_device_info_get()` / `svc_device_info_json()`；固件、TinyRT、SDK 分别从 `esp32/VERSION`、`tinyrt/VERSION`、`tinyrt-sdk/VERSION` 构建，初始均 0.0.1。Settings 版本行显示固件版本并进入五模块详情；脚本 `--info` 支持 BLE/USB，详情不列游戏子应用。

- [x] 设置持久化行为测试 RED/GREEN：0/2 映射、保留 1、失败、接收 guard、冷启动、默认恢复。
- [x] 两项传输通道、指定图标和等待文案；USB 不触发 BLE 搜索/配对超时。
- [x] 版本服务与 BLE/USB 查询、Settings 版本子页、五字号字体同批更新及原图标保留。
- [x] OTA 单一所有者、会话/长度/CRC/重放/验签/取消并发及关闭生命周期。
- [x] USB 有界帧、日志同步、单一输入归属及客户端依赖隔离。
- [x] 完整 native/客户端测试与 Windows 仿真截图。
- [x] 最终固件构建及镜像容量验证，恢复原 3 MiB 布局与应用更新空间。
- [x] 完整板备份、数据检查及 USB 固件升级/重启/版本查询（主线程板测）。
- [x] BLE 设备版本查询（主线程板测）。
- [x] BLE 最终生产固件升级：2,756,608 字节、146.4 秒、0 重传；冷启动 0.0.1，OTA seq=3/state=VALID。
- [x] 验收结果记录；提交 main、push 及远端核对由根任务收尾。

## 原始计划（设计历史，已由最终范围取代）

以下三通道、Wi-Fi 与 3.5 MiB 扩槽相关任务仅保留历史，不再作为本次待办；实际进度以上述清单为准。

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Settings 保存 BLE/Wi-Fi/USB 三选一，首版三个通道均能传签名 .bin，校验通过后切换备用 OTA 槽。

**Architecture:** svc_ota 独占会话和 Flash 写入，BLE sink 与 USB/Wi-Fi 适配器调用同一组受控会话接口。svc_settings 保存通道偏好，UI 按实际通道显示提示；未来应用包复用通道，但接入自身安装服务。

**Tech Stack:** ESP-IDF 6.1、FreeRTOS、LVGL 9.5、NimBLE、USB Serial/JTAG、SoftAP HTTP、Python。

**Spec:** ../specs/2026-10-03-multi-transport-ota-design.md

## Global Constraints

- 用户已确认 Settings 方案并授权烧录测试、成功后提交 main 和 push。当前主线工作区清洁，Windows 仿真直接引用该路径；本次原位执行。
- Settings 图标 U+E622，颜色 #1E8E3E，参考用户提供的 SquareLine ui_font_iconfont60.c。
- 首版仅新增固件 .bin；BLE 素材和应用已有路径保持兼容。后续应用传输必须支持同一三通道选择。
- 后续用户确认扩为双 3.5 MiB 槽，保留 5 MiB 素材、应用包库缩至 3968 KiB；完整备份、校验并保留数据后迁移。不改签名私钥或烧写 eFuse。
- 文字与字体五字号同批更新，所有界面文案按实际通道显示。

## Review Focus

- 写入和取消并发：写入/结束/中止共用操作锁，UI 快照使用短锁。
- 旧会话或其他通道消息：channel + session 验证，不能干扰当前会话。
- 断连、长度不齐、超时、错误 CRC：拒绝完成，不切启动槽；重复最后块幂等。
- USB 日志及测试控制台：有界帧重新同步，单一输入归属。
- UI 退出和选择：停止确认后返回，设置只保存偏好，不启动服务。

### Task 1: Settings、图标与文案

**Files:** svc_settings.c/.h、ui_menu_settings.c、ui_menu_transfer.c、ui_transfer_state.h、strings.csv、字体生成脚本、simulator_stubs.c、设置/UI 测试。

**Interfaces:** svc_transfer_channel_t 定义于 svc_transfer.h；svc_settings_transfer_get/set；svc_ota_status_t 增加 transport、ssid、password、address。

- [ ] 添加设置持久化、无效值、存储失败与恢复默认的行为测试并观察失败。
- [ ] 实现三选一与指定图标，保存成功才更新“当前”。
- [ ] 按实际通道改等待/连接/失败提示，Wi-Fi 显示连接信息，USB 显示连接提示；新通道不显示蓝牙配对。
- [ ] 更新五字号字体、仿真替身及截图验证。

### Task 2: 共享 OTA 所有者

**Files:** svc_ota.c/.h、svc_transfer.h、svc_ota_transport.h、会话行为测试及其平台替身。

**Interfaces:** svc_ota_session_begin(channel,total,&session)、write(channel,session,offset,data,len)、finish(channel,session)、abort(channel,session)、svc_ota_transport_connected(channel,bool)。最大块 32768 字节。

- [ ] 测试会话互斥、旧会话、重复块、错偏移、越界、结束长度、校验失败和启动槽顺序并观察失败。
- [ ] 分离操作锁和快照锁；升级只写备用槽，校验成功才切启动槽。
- [ ] BLE sink 适配同一所有者，enable 读取偏好，disable 按活动通道停止。
- [ ] USB/Wi-Fi 适配器起停与状态联动，关闭后禁止迟到请求。

### Task 3: USB/Wi-Fi 与发送脚本

**Files:** svc_ota_usb.c、svc_ota_wifi.c、svc_ota_transport.h、svc_apps_test.c、CMakeLists.txt、ota_push.py 与传输协议/客户端测试。

**Interfaces:** svc_ota_usb_start/stop；svc_ota_wifi_start/stop/info；USB 控制台读取前调用 svc_ota_usb_poll（服务运行时将输入归属交给接收器）。协议端点和帧格式两端同任务维护。

- [ ] 添加帧边界/CRC/日志混入、客户端参数/依赖隔离、HTTP 会话和幂等重试测试并观察失败。
- [ ] 实现仅在本地接收页启用的 SoftAP 与 HTTP 固件服务，随机热点密码、有界请求。
- [ ] 实现 USB 有界 CRC 帧接收与日志同步，避免两个消费者读取。
- [ ] --transport ble 默认兼容，wifi/usb 延迟依赖加载，设备确认成功后才报告成功。

### Task 4: 综合验收和交付

- [ ] 运行完整 UI 与工具测试，Windows 仿真截图检查。
- [ ] build_utf8.bat 构建并核对镜像大小。
- [ ] 识别设备、保留当前分区/数据，仅部署新 app；真实 BLE/USB/Wi-Fi 分别传同一签名固件并检查重启与回滚确认。
- [ ] 自审接口、生命周期、签名和会话边界；记录实测结果及未验证项。
- [ ] 验证成功后提交 main 并 push，确认远端提交一致。

设备最终 3 MiB 布局读回检查：素材、包库与应用存档逐字节一致；两个原有应用（sky-hop v2、wave-axis v1）均正常识别。测试控制台在最终固件中关闭。

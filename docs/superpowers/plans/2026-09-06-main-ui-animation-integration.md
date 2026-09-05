# main UI、压缩动画与上位机同步集成计划

用户最终决定：UI/UX、动画完全采用 main；传输不支持时同步修改指定上位机任务。此决定取代本轮前面未定的 EEPA-only/压缩格式兼容选项。

固定基线：固件分支 `codex/integrate-main-dev-hybrid`，HEAD `5cec774`，合入 main `f2dce41`。保留 merge 历史，不 rebase、不 force-push、不操作设备。

## 执行与验证

- [x] 采用 main 的 Home / GIF / Menu Host / Sheet / KEY / charge/shutdown、EEGF、EENV 与 BLE 素材协议；通知指定上位机任务实现同一合同和共享 fixtures。
- [x] 解决 main 的 UI、svc、main 入口及构建冲突。正式运行时只使用 main BLE host 与裸 asset_store；旧 EEPA、SPIFFS Wallpaper worker 和独立 Launcher 源码留作分支历史参考，不进入固件依赖闭包。
- [x] 将本分支 Weather / Pomodoro / Codex Usage 业务接入 main 的 Menu Host 局部 View：main 控件样式、语言通知、KEY 返回，无旧长按退出/独立 screen 跳转。业务状态在 app domain/tasks，UI 从 app_bridge 读取。
- [x] BSP 使用 main 显示缓冲策略并保留 V1/S3 profile 触摸选择、GPIO 和公开接口；调整构建 wrapper 的 OTA 双槽产物与分区校验，禁止沿用旧 factory/storage 假设。
- [x] 保留 main 的 UI/素材/settings/BLE stop 回归；对新增局部 APP 接入、单一运行时所有权、两端 EEGF/EENV fixtures 增加验证。旧 raw-v2 架构测试标为历史，不把删掉断言当作通过。
- [x] 双 profile 构建，检查依赖闭包、分区容量及无二进制/缓存/日志误入提交。独立复核冲突和行为后提交普通 merge。
- [x] 更新差异清单：逐项列明 main 新内容、分支保留能力、停用旧运行时、各冲突决策和验证状态；等待上位机任务实际整改结果并记录剩余实机验收。

## 所有权

主任务负责协议协调、UI/svc/app 接入与总体验证。独立 BSP/profile 子任务只编辑 BSP、profile、构建/烧录 wrapper 及其针对性测试，不碰 UI、app、svc。所有 merge 提交由主任务统一完成。

## 协议取舍

采用 main `components/ble_ota/BLE_PROTOCOL.md` 和 `tools/ble_ota_proto.py` 的现有字节契约，不设计一个名为 EEPA v2 的压缩变体。上位机按发现的 service UUID 选择 main 协议；旧固件兼容路径可在上位机保留，不能向旧 EEPA 固件发送 EEGF。

本轮不自动清素材、不烧录/擦除，不以原设备的配对状态证明新协议已验收。OTA 签名配置依照 main 与现有可用构建环境核验，密钥不进入提交。

完成证据见 [集成报告](../../reports/2026-09-06-main-ui-animation-integration.md)。实机验收明确排除在本轮代码整合范围外。

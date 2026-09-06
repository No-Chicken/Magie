# 集成分支合入 main：Launcher 架构审查

审查基线为远端 main `f2dce4122837a525c0b93ac95444d2370748e1f5`（2026-09-05 21:43:10 +08:00），候选 `aff4286877aba289f7c6ea0b916cf3c0fe9cc7cd`。2026-09-06 已执行 fetch 并核对远端分支；没有更新的 main 提交，也没有另一个名含 launcher 的远端分支。main 是候选祖先，候选比 main 多 194 个历史提交。本报告不把历史提交数当作现行功能数。

用户明确授权方向为「当前集成分支 → main」，条件为适配最新 main Launcher、App 位于 Launcher 下层；保留已实机验收的视觉与上滑返回。

## 结论

未发现阻止合并的架构问题。三个 App 在 UI 与导航层是 Launcher 的子模块；后台领域服务没有 UI 对象，不应由 Launcher 管理其计时或任务生命周期。新增 BSP/profile、工具与协议防御性修复属于各自底层职责，不能笼统称所有新增文件都是子 App。

```text
main 启动编排（沿用 main）
├─ UI 唯一所有者：LVGL task / display lock
│  └─ main 页面管理器 → Home / Sheet
│     └─ BOTTOM Launcher / MenuHost
│        └─ ui_subapps_entry / icon / state
│           ├─ Pomodoro View → duration 子 View
│           ├─ Codex Usage View
│           └─ Weather View
└─ app 的 menu_runtime（无 LVGL）
   └─ 三个 App 的 task / domain / provider
      ⇄ app_bridge typed command / state ⇄ UI
```

## 分层与所有权核验

| 边界 | 证据与结论 |
| --- | --- |
| 全局页面 | ui.c 仅注册 main 的 startup/home/gif/settings/shutdown/charge 六页；三个 App 无全局注册，不调用 lv_lib_pm_* |
| 子模块入口 | subapps/ui_subapps.h 提供 entry/icon/state；MenuHost 按 App id 打开，root 仅向图标工厂请求轻量控件 |
| 父子生命周期 | MenuHost 创建 parent 并管理 mount/unmount、栈与 root 选择；子 App 仅构建该 parent 下的控件；离场屏由 LVGL 删除 |
| 业务边界 | app 不依赖 UI/LVGL，UI 不包含 App 私有 task/domain/provider；命令由 bridge 排队，状态在 UI timer 读取 |
| 字体与图片 | main 字体角色和双 draw unit 保留；App 字体进入前一次展开且不再改写；Weather 像素归实际对象删除回调释放 |
| 交互 | 子页上滑返回 Launcher 根，KEY 逐级 pop；滚轮与横向翻页归各 App；传输页原锁定保留 |
| 配置 | Pomodoro RAM 时长、原 demo/random provider 保留；全局语言/亮度/音量继续 main svc_settings，不引入另一套持久化所有者 |
| 旧系统 | 两 profile 的真实 compile_commands 均不含旧 Wallpaper worker/services、BLE/storage provider、wallpaper_animation 或 eebadge_storage；旧独立 Launcher 源码已删除 |

独立只读审查同样未发现 UI/runtime 层级或资源生命周期阻塞项。静态审查与运行测试互补；不声称逐行人工复核了全部生成字体或已覆盖所有实机异常。

## 相对 main 的框架增量

- 页面管理器、Sheet、ui_input、Wallpaper/GIF 页面、充电页、asset_store、svc、main/main.c，以及 16/32 MiB 分区表与 main 无差异。
- Home 仅接入子页返回与 Sheet 手势所有权；MenuHost/root/model 增加子 App 入口、图标与局部栈处理。UI 顶层增加 typed state 分发，未增加另一套导航树。
- BSP 保留 profile、独立触摸驱动选择、RTC UTC 换算修复和显示诊断；显示中无播放器、App 或协议解码器。
- gif_bank 增加未对齐读取及所有帧边界检查，EEGF 格式不变；ble_ota 去除与锁定 IDF 自动 DLE 重复的请求，保留单一 BLE host。
- 构建限定 main 传递依赖，选择对应 profile/分区并校验产物；唯一被删除的 main 文件是通用 dependencies.lock，改用 profile 分开的本地解析锁，避免两个触摸依赖图共用锁。
- 历史 EEPA/SPIFFS/rebind 源码与 fixtures 仍在仓库作参考，未重新启用；它们不是当前产品支持的协议或运行模块。

## 非阻塞遗留

app_bridge 仍为旧 Wallpaper navigation API 初始化一个 8 × 56 = 448 字节载荷的队列（另有 RTOS 元数据），失败与退出路径会释放。当前生产代码没有向它入队或消费的调用，只有排除的旧 task_runtime 使用。它是额外启动分配和后续可清理的兼容遗留，不构成第二个导航所有者。本次保持已验收运行代码，没有为此扩大改动。

## 验证及合并边界

- 当前候选 Suite all 10/10，通过真实 LVGL、业务、服务、EEGF fixtures 和 profile/烧录工具回归。
- 字体 CTest 7/7；12 份天气像素原数据核验通过。
- v1、s3 顺序构建均成功，签名镜像均 2035712 字节，各自槽为 2097152 / 4194304 字节。
- 用户此前已确认 60f6274 的上滑返回正常，其他显示和功能正常；当前候选其后只有文档提交。
- 设备仍保留此前临时 factory/Pet 保护布局；本次仅审查与 Git 合并，不烧录、迁移数据或宣称双 OTA 实机验收通过。
- 没有受跟踪的构建目录、缓存、签名私钥、串口日志或构建产物；协议 fixtures 是明确版本化的测试输入。
- 合并采用普通两父提交 merge，保留历史；不 rebase/squash/force-push。推送前再次确认远端 main 未变化，合并树必须与已审查候选完全一致。

## 全部增量清单

此表固定为审查快照 aff4286 相对 f2dce41：共 412 项，A=363、M=48、D=1；本报告自身后续新增不计入快照。编译列只用于 C/C++ 源文件，来自两 profile 实际 compile_commands，不将头文件或脚本误称为运行时。

| 状态 | 文件 | C/C++ 编译范围 |
| --- | --- | --- |
| A | `.gitattributes` | — |
| A | `.gitignore` | — |
| A | `.superpowers/sdd/progress.md` | — |
| A | `.superpowers/sdd/task-5-report.md` | — |
| A | `.superpowers/sdd/task-6-report.md` | — |
| A | `.superpowers/sdd/task-7-report.md` | — |
| A | `.superpowers/sdd/task-8-report.md` | — |
| A | `.superpowers/sdd/uncompressed-animation-task-5-report.md` | — |
| A | `.superpowers/sdd/uncompressed-animation-task-6-report.md` | — |
| A | `.superpowers/sdd/uncompressed-animation-task-7-report.md` | — |
| A | `docs/architecture/firmware-architecture.md` | — |
| A | `docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md` | — |
| A | `docs/handover/2026-08-11-main-dev-hybrid-integration.md` | — |
| A | `docs/handover/2026-08-29-main-base-beyond-integration.md` | — |
| A | `docs/handover/2026-09-06-launcher-retirement.md` | — |
| A | `docs/handover/2026-09-06-main-alignment-inventory.md` | — |
| A | `docs/handover/2026-09-06-main-compressed-animation-app-brief.md` | — |
| A | `docs/protocols/fixtures/main-eegf.README.md` | — |
| A | `docs/protocols/fixtures/main-eegf.provenance.json` | — |
| A | `docs/protocols/fixtures/main-eegf/animation-transfer.json` | — |
| A | `docs/protocols/fixtures/main-eegf/animation.asset` | — |
| A | `docs/protocols/fixtures/main-eegf/animation.eenv` | — |
| A | `docs/protocols/fixtures/main-eegf/decode-length.eegf` | — |
| A | `docs/protocols/fixtures/main-eegf/malformed-offset.eegf` | — |
| A | `docs/protocols/fixtures/main-eegf/manifest.json` | — |
| A | `docs/protocols/fixtures/main-eegf/production-466-twoframe-zlib.eegf` | — |
| A | `docs/protocols/fixtures/main-eegf/source-compositing-zlib.eegf` | — |
| A | `docs/protocols/fixtures/main-eegf/source-compositing.gif` | — |
| A | `docs/protocols/fixtures/main-eegf/static-zlib.eegf` | — |
| A | `docs/protocols/fixtures/main-eegf/static.asset` | — |
| A | `docs/protocols/fixtures/main-eegf/static.eenv` | — |
| A | `docs/protocols/fixtures/main-eegf/truncated.eegf` | — |
| A | `docs/protocols/fixtures/main-eegf/twoframe-mjpeg.eegf` | — |
| A | `docs/protocols/fixtures/main-eegf/twoframe-zlib.eegf` | — |
| A | `docs/protocols/wallpaper-animation-package-v2.md` | — |
| A | `docs/protocols/wallpaper-rebind-v1.md` | — |
| A | `docs/protocols/wallpaper-storage-info-v1.md` | — |
| A | `docs/protocols/wallpaper-transfer-v1.md` | — |
| A | `docs/protocols/wallpaper-transfer-v2.md` | — |
| A | `docs/reports/2026-07-25-firmware-migration-report.md` | — |
| A | `docs/reports/2026-08-25-wallpaper-animation-stage-verification.md` | — |
| A | `docs/reports/2026-09-06-app-visual-restoration.md` | — |
| A | `docs/reports/2026-09-06-main-ble-hardware-acceptance.md` | — |
| A | `docs/reports/2026-09-06-main-launcher-apps.md` | — |
| A | `docs/reports/2026-09-06-main-launcher-hardware.md` | — |
| A | `docs/reports/2026-09-06-main-ui-animation-integration.md` | — |
| A | `docs/reports/2026-09-06-subapp-isolation.md` | — |
| A | `docs/superpowers/plans/2026-07-25-eebadge-firmware-migration.md` | — |
| A | `docs/superpowers/plans/2026-07-25-pomodoro-simulator-restoration.md` | — |
| A | `docs/superpowers/plans/2026-07-25-simulator-interaction-parity.md` | — |
| A | `docs/superpowers/plans/2026-07-25-wallpaper-ble-flash.md` | — |
| A | `docs/superpowers/plans/2026-07-25-weather-session-random-provider.md` | — |
| A | `docs/superpowers/plans/2026-07-26-pomodoro-progress-animation-fix.md` | — |
| A | `docs/superpowers/plans/2026-07-26-weather-hold-exit.md` | — |
| A | `docs/superpowers/plans/2026-07-27-spiffs-blank-partition-bootstrap.md` | — |
| A | `docs/superpowers/plans/2026-08-07-animated-wallpaper.md` | — |
| A | `docs/superpowers/plans/2026-08-09-wallpaper-rebind.md` | — |
| A | `docs/superpowers/plans/2026-08-11-main-dev-hybrid-integration.md` | — |
| A | `docs/superpowers/plans/2026-08-15-launcher-root-single-wallpaper.md` | — |
| A | `docs/superpowers/plans/2026-08-15-wallpaper-root-global-settings.md` | — |
| A | `docs/superpowers/plans/2026-08-16-wallpaper-single-owner-navigation.md` | — |
| A | `docs/superpowers/plans/2026-08-23-wallpaper-idempotent-dedup-stack-budget.md` | — |
| A | `docs/superpowers/plans/2026-08-23-wallpaper-page-details-auto-hide.md` | — |
| A | `docs/superpowers/plans/2026-08-30-uncompressed-animated-wallpaper-firmware.md` | — |
| A | `docs/superpowers/plans/2026-09-06-app-visual-restoration.md` | — |
| A | `docs/superpowers/plans/2026-09-06-main-launcher-apps-cleanup.md` | — |
| A | `docs/superpowers/plans/2026-09-06-main-ui-animation-integration.md` | — |
| A | `docs/superpowers/plans/2026-09-06-subapp-isolation.md` | — |
| A | `docs/superpowers/specs/2026-07-25-eebadge-firmware-migration-design.md` | — |
| A | `docs/superpowers/specs/2026-07-25-pomodoro-simulator-restoration-design.md` | — |
| A | `docs/superpowers/specs/2026-07-25-simulator-interaction-parity-design.md` | — |
| A | `docs/superpowers/specs/2026-07-25-wallpaper-ble-flash-design.md` | — |
| A | `docs/superpowers/specs/2026-07-25-weather-session-random-provider-design.md` | — |
| A | `docs/superpowers/specs/2026-07-26-weather-hold-exit-design.md` | — |
| A | `docs/superpowers/specs/2026-08-07-animated-wallpaper-design.md` | — |
| A | `docs/superpowers/specs/2026-08-09-wallpaper-rebind-design.md` | — |
| A | `docs/superpowers/specs/2026-08-11-main-dev-hybrid-integration-design.md` | — |
| A | `docs/superpowers/specs/2026-08-15-launcher-root-single-wallpaper-design.md` | — |
| A | `docs/superpowers/specs/2026-08-15-wallpaper-root-global-settings-design.md` | — |
| A | `docs/superpowers/specs/2026-08-16-wallpaper-single-owner-navigation-design.md` | — |
| A | `docs/superpowers/specs/2026-08-23-wallpaper-idempotent-dedup-stack-budget-design.md` | — |
| A | `docs/superpowers/specs/2026-08-23-wallpaper-page-details-auto-hide-design.md` | — |
| A | `docs/superpowers/specs/2026-08-30-uncompressed-animated-wallpaper-design.md` | — |
| M | `esp32/.gitignore` | — |
| M | `esp32/CMakeLists.txt` | — |
| M | `esp32/README.md` | — |
| A | `esp32/cmake/eebadge_profile.cmake` | — |
| M | `esp32/components/app/CMakeLists.txt` | — |
| M | `esp32/components/app/app.c` | v1, s3 |
| A | `esp32/components/app/domain/codex_usage/codex_usage_cache.c` | v1, s3 |
| A | `esp32/components/app/domain/codex_usage/codex_usage_cache.h` | — |
| A | `esp32/components/app/domain/codex_usage/codex_usage_format.c` | v1, s3 |
| A | `esp32/components/app/domain/codex_usage/codex_usage_format.h` | — |
| A | `esp32/components/app/domain/codex_usage/codex_usage_model.h` | — |
| A | `esp32/components/app/domain/codex_usage/codex_usage_state.c` | v1, s3 |
| A | `esp32/components/app/domain/codex_usage/codex_usage_state.h` | — |
| A | `esp32/components/app/domain/pomodoro/pomodoro_state.c` | v1, s3 |
| A | `esp32/components/app/domain/pomodoro/pomodoro_state.h` | — |
| A | `esp32/components/app/domain/wallpaper/wallpaper_state.c` | 未进入固件编译 |
| A | `esp32/components/app/domain/wallpaper/wallpaper_state.h` | — |
| A | `esp32/components/app/domain/weather/weather_cache.c` | v1, s3 |
| A | `esp32/components/app/domain/weather/weather_cache.h` | — |
| A | `esp32/components/app/domain/weather/weather_content.c` | v1, s3 |
| A | `esp32/components/app/domain/weather/weather_content.h` | — |
| A | `esp32/components/app/domain/weather/weather_model.h` | — |
| A | `esp32/components/app/domain/weather/weather_scene.c` | v1, s3 |
| A | `esp32/components/app/domain/weather/weather_scene.h` | — |
| A | `esp32/components/app/domain/weather/weather_state.c` | v1, s3 |
| A | `esp32/components/app/domain/weather/weather_state.h` | — |
| M | `esp32/components/app/include/app.h` | — |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.h` | — |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_fence.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_fence.h` | — |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.h` | — |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h` | — |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.h` | — |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.h` | — |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.h` | — |
| A | `esp32/components/app/providers/demo/codex_usage/codex_usage_service_fake.c` | v1, s3 |
| A | `esp32/components/app/providers/demo/codex_usage/codex_usage_service_fake.h` | — |
| A | `esp32/components/app/providers/random/weather/weather_random_esp32.c` | v1, s3 |
| A | `esp32/components/app/providers/random/weather/weather_service_random.c` | v1, s3 |
| A | `esp32/components/app/providers/random/weather/weather_service_random.h` | — |
| A | `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.h` | — |
| A | `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c` | 未进入固件编译 |
| A | `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_auth_loss.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_auth_loss.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_radio_start.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_radio_start.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_reset_guard.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_reset_guard.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_shutdown_guard.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_shutdown_guard.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_worker.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_worker.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_worker_projection.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_io_worker_projection.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_protocol.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_protocol.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_rebind_service.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_rebind_service.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_rebind_session.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_rebind_session.h` | — |
| A | `esp32/components/app/services/wallpaper/wallpaper_transfer_service.c` | 未进入固件编译 |
| A | `esp32/components/app/services/wallpaper/wallpaper_transfer_service.h` | — |
| A | `esp32/components/app/tasks/task_codex_usage.c` | v1, s3 |
| A | `esp32/components/app/tasks/task_codex_usage.h` | — |
| A | `esp32/components/app/tasks/task_menu_runtime.c` | v1, s3 |
| A | `esp32/components/app/tasks/task_menu_runtime.h` | — |
| A | `esp32/components/app/tasks/task_pomodoro.c` | v1, s3 |
| A | `esp32/components/app/tasks/task_pomodoro.h` | — |
| A | `esp32/components/app/tasks/task_runtime.c` | 未进入固件编译 |
| A | `esp32/components/app/tasks/task_runtime.h` | — |
| A | `esp32/components/app/tasks/task_runtime_command_router.c` | 未进入固件编译 |
| A | `esp32/components/app/tasks/task_runtime_command_router.h` | — |
| A | `esp32/components/app/tasks/task_wallpaper.c` | 未进入固件编译 |
| A | `esp32/components/app/tasks/task_wallpaper.h` | — |
| A | `esp32/components/app/tasks/task_weather.c` | v1, s3 |
| A | `esp32/components/app/tasks/task_weather.h` | — |
| M | `esp32/components/app_bridge/CMakeLists.txt` | — |
| M | `esp32/components/app_bridge/app_bridge.c` | v1, s3 |
| M | `esp32/components/app_bridge/include/app_bridge.h` | — |
| A | `esp32/components/app_bridge/include/eebadge/events/app_event_ids.h` | — |
| A | `esp32/components/app_bridge/include/eebadge/events/ui_command.h` | — |
| A | `esp32/components/app_bridge/include/eebadge/events/ui_state.h` | — |
| A | `esp32/components/app_bridge/include/eebadge/events/wallpaper_navigation.h` | — |
| A | `esp32/components/app_bridge/wallpaper_navigation.c` | v1, s3 |
| M | `esp32/components/ble_ota/BLE_PROTOCOL.md` | — |
| M | `esp32/components/ble_ota/ble_ota.c` | v1, s3 |
| M | `esp32/components/bsp_eebadge/CMakeLists.txt` | — |
| M | `esp32/components/bsp_eebadge/Kconfig` | — |
| M | `esp32/components/bsp_eebadge/boards/board_select.h` | — |
| A | `esp32/components/bsp_eebadge/boards/eebadge_s3/board.h` | — |
| M | `esp32/components/bsp_eebadge/boards/eebadge_v1/board.h` | — |
| M | `esp32/components/bsp_eebadge/bsp_audio.c` | v1, s3 |
| M | `esp32/components/bsp_eebadge/bsp_display.c` | v1, s3 |
| A | `esp32/components/bsp_eebadge/bsp_display_mask.c` | 未进入固件编译 |
| A | `esp32/components/bsp_eebadge/bsp_lvgl_memory.c` | 未进入固件编译 |
| M | `esp32/components/bsp_eebadge/bsp_pmic.cpp` | v1, s3 |
| M | `esp32/components/bsp_eebadge/bsp_private.h` | — |
| M | `esp32/components/bsp_eebadge/bsp_rtc.c` | v1, s3 |
| A | `esp32/components/bsp_eebadge/bsp_selftest.c` | v1, s3 |
| A | `esp32/components/bsp_eebadge/bsp_wallpaper_image.c` | 未进入固件编译 |
| M | `esp32/components/bsp_eebadge/idf_component.yml` | — |
| M | `esp32/components/bsp_eebadge/include/bsp_display.h` | — |
| A | `esp32/components/bsp_eebadge/include/bsp_display_mask.h` | — |
| M | `esp32/components/bsp_eebadge/include/bsp_eebadge.h` | — |
| A | `esp32/components/bsp_eebadge/include/bsp_selftest.h` | — |
| A | `esp32/components/bsp_eebadge/include/bsp_wallpaper_image.h` | — |
| A | `esp32/components/eebadge_storage/CMakeLists.txt` | — |
| A | `esp32/components/eebadge_storage/include/eebadge/storage.h` | — |
| A | `esp32/components/eebadge_storage/include/eebadge/storage_nvs_migration.h` | — |
| A | `esp32/components/eebadge_storage/storage_nvs.c` | 未进入固件编译 |
| A | `esp32/components/eebadge_storage/storage_spiffs.c` | 未进入固件编译 |
| A | `esp32/components/eebadge_storage/storage_spiffs_reclaim.c` | 未进入固件编译 |
| A | `esp32/components/eebadge_touch_cst820/CMakeLists.txt` | — |
| A | `esp32/components/eebadge_touch_cst820/idf_component.yml` | — |
| A | `esp32/components/esp_lcd_touch_cst9217/CMakeLists.txt` | — |
| A | `esp32/components/esp_lcd_touch_cst9217/LICENSE` | — |
| A | `esp32/components/esp_lcd_touch_cst9217/esp_lcd_touch_cst9217.c` | s3 |
| A | `esp32/components/esp_lcd_touch_cst9217/idf_component.yml` | — |
| A | `esp32/components/esp_lcd_touch_cst9217/include/esp_lcd_touch_cst9217.h` | — |
| M | `esp32/components/gif_player/gif_bank.c` | v1, s3 |
| M | `esp32/components/ui/CMakeLists.txt` | — |
| M | `esp32/components/ui/README.md` | — |
| M | `esp32/components/ui/fonts/font_cjk_18.c` | v1, s3 |
| M | `esp32/components/ui/fonts/font_cjk_24.c` | v1, s3 |
| M | `esp32/components/ui/fonts/font_cjk_36.c` | v1, s3 |
| M | `esp32/components/ui/fonts/font_cjk_48.c` | v1, s3 |
| M | `esp32/components/ui/i18n/gen_i18n.py` | — |
| M | `esp32/components/ui/i18n/strings.csv` | — |
| M | `esp32/components/ui/pages/home/ui_page_home.c` | v1, s3 |
| M | `esp32/components/ui/pages/menu/ui_menu_host.c` | v1, s3 |
| M | `esp32/components/ui/pages/menu/ui_menu_host.h` | — |
| M | `esp32/components/ui/pages/menu/ui_menu_model.c` | v1, s3 |
| M | `esp32/components/ui/pages/menu/ui_menu_model.h` | — |
| M | `esp32/components/ui/pages/menu/ui_menu_root.c` | v1, s3 |
| M | `esp32/components/ui/pages/menu/views/ui_menu_views.c` | v1, s3 |
| M | `esp32/components/ui/pages/menu/views/ui_menu_views.h` | — |
| A | `esp32/components/ui/subapps/README.md` | — |
| A | `esp32/components/ui/subapps/codex_usage/ui_menu_codex_usage.c` | v1, s3 |
| A | `esp32/components/ui/subapps/codex_usage/ui_menu_codex_usage.h` | — |
| A | `esp32/components/ui/subapps/fonts/manifest.json` | — |
| A | `esp32/components/ui/subapps/fonts/ui_app_font_16.c` | v1, s3 |
| A | `esp32/components/ui/subapps/fonts/ui_app_font_18.c` | v1, s3 |
| A | `esp32/components/ui/subapps/fonts/ui_app_font_20.c` | v1, s3 |
| A | `esp32/components/ui/subapps/fonts/ui_app_font_28.c` | v1, s3 |
| A | `esp32/components/ui/subapps/fonts/ui_app_font_38.c` | v1, s3 |
| A | `esp32/components/ui/subapps/fonts/ui_app_font_58.c` | v1, s3 |
| A | `esp32/components/ui/subapps/fonts/ui_app_font_storage.h` | — |
| A | `esp32/components/ui/subapps/fonts/ui_app_visual.c` | v1, s3 |
| A | `esp32/components/ui/subapps/fonts/ui_app_visual.h` | — |
| A | `esp32/components/ui/subapps/pomodoro/ui_menu_pomodoro.c` | v1, s3 |
| A | `esp32/components/ui/subapps/pomodoro/ui_menu_pomodoro.h` | — |
| A | `esp32/components/ui/subapps/ui_subapp_icons.c` | v1, s3 |
| A | `esp32/components/ui/subapps/ui_subapps.c` | v1, s3 |
| A | `esp32/components/ui/subapps/ui_subapps.h` | — |
| A | `esp32/components/ui/subapps/weather/ui_menu_weather.c` | v1, s3 |
| A | `esp32/components/ui/subapps/weather/ui_menu_weather.h` | — |
| A | `esp32/components/ui/subapps/weather/weather_art/generate.py` | — |
| A | `esp32/components/ui/subapps/weather/weather_art/manifest.json` | — |
| A | `esp32/components/ui/subapps/weather/weather_art/weather_art.c` | v1, s3 |
| A | `esp32/components/ui/subapps/weather/weather_art/weather_art.h` | — |
| M | `esp32/components/ui/ui.c` | v1, s3 |
| A | `esp32/components/wallpaper_animation/CMakeLists.txt` | — |
| A | `esp32/components/wallpaper_animation/include/eebadge/wallpaper_animation.h` | — |
| A | `esp32/components/wallpaper_animation/include/eebadge/wallpaper_animation_player.h` | — |
| A | `esp32/components/wallpaper_animation/wallpaper_animation.c` | 未进入固件编译 |
| A | `esp32/components/wallpaper_animation/wallpaper_animation_player.c` | 未进入固件编译 |
| A | `esp32/components/wallpaper_animation/wallpaper_animation_player_core.c` | 未进入固件编译 |
| A | `esp32/components/wallpaper_animation/wallpaper_animation_player_core.h` | — |
| D | `esp32/dependencies.lock` | — |
| A | `esp32/environment.lock.json` | — |
| A | `esp32/partitions/partitions_32mb_v2.csv` | — |
| A | `esp32/porting/README.md` | — |
| A | `esp32/porting/source-lock.json` | — |
| A | `esp32/porting/source-map.json` | — |
| M | `esp32/sdkconfig.defaults` | — |
| A | `esp32/sdkconfig.defaults.eebadge_s3` | — |
| A | `esp32/sdkconfig.defaults.eebadge_v1` | — |
| M | `esp32/sdkconfig.defaults.esp32s3` | — |
| A | `esp32/tests/architecture/architecture-gate.psm1` | — |
| A | `esp32/tests/architecture/branch-policy.test.ps1` | — |
| A | `esp32/tests/architecture/lvgl-ownership.test.ps1` | — |
| A | `esp32/tests/architecture/nvs-ownership.test.ps1` | — |
| A | `esp32/tests/architecture/random-provider-dependency.test.ps1` | — |
| A | `esp32/tests/architecture/wallpaper-animation-performance.test.ps1` | — |
| A | `esp32/tests/architecture/wallpaper-ble-layering.test.ps1` | — |
| A | `esp32/tests/architecture/wallpaper-ble-review.test.ps1` | — |
| A | `esp32/tests/architecture/wallpaper-capacity-worker.test.ps1` | — |
| A | `esp32/tests/architecture/wallpaper-rebind-contract.test.ps1` | — |
| A | `esp32/tests/architecture/wallpaper-v2-gatt.test.ps1` | — |
| A | `esp32/tests/bsp/bsp-contract.test.ps1` | — |
| A | `esp32/tests/bsp/cst9217-report-ack.test.ps1` | — |
| A | `esp32/tests/bsp/eebadge-175c-reset-pins.test.ps1` | — |
| A | `esp32/tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin` | — |
| A | `esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin` | — |
| A | `esp32/tests/fixtures/wallpaper-animation/transfer-v2-golden.json` | — |
| A | `esp32/tests/historical/README.md` | — |
| A | `esp32/tests/historical/architecture-component-layering.historical.ps1` | — |
| A | `esp32/tests/historical/architecture-project-structure.historical.ps1` | — |
| A | `esp32/tests/historical/architecture-wallpaper-value-contract.historical.ps1` | — |
| A | `esp32/tests/historical/bsp-display-performance.historical.ps1` | — |
| A | `esp32/tests/host/CMakeLists.txt` | — |
| A | `esp32/tests/host/app-events-host.test.ps1` | — |
| A | `esp32/tests/host/app_bridge_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/business-runtime-contract.test.ps1` | — |
| A | `esp32/tests/host/display_disc_mask_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/domain_models_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/eepa_conformance_test.py` | — |
| A | `esp32/tests/host/fakes/fake_ble_runtime.c` | 未进入固件编译 |
| A | `esp32/tests/host/fakes/fake_lvgl.c` | 未进入固件编译 |
| A | `esp32/tests/host/fakes/fake_runtime.c` | 未进入固件编译 |
| A | `esp32/tests/host/fakes/fake_wallpaper_storage.c` | 未进入固件编译 |
| A | `esp32/tests/host/fakes/fake_wallpaper_storage.h` | — |
| A | `esp32/tests/host/fakes/include/esp_err.h` | — |
| A | `esp32/tests/host/fakes/include/esp_event.h` | — |
| A | `esp32/tests/host/fakes/include/esp_heap_caps.h` | — |
| A | `esp32/tests/host/fakes/include/esp_log.h` | — |
| A | `esp32/tests/host/fakes/include/esp_partition.h` | — |
| A | `esp32/tests/host/fakes/include/esp_spiffs.h` | — |
| A | `esp32/tests/host/fakes/include/esp_timer.h` | — |
| A | `esp32/tests/host/fakes/include/fake_ble_runtime.h` | — |
| A | `esp32/tests/host/fakes/include/fake_runtime.h` | — |
| A | `esp32/tests/host/fakes/include/freertos/FreeRTOS.h` | — |
| A | `esp32/tests/host/fakes/include/freertos/queue.h` | — |
| A | `esp32/tests/host/fakes/include/freertos/semphr.h` | — |
| A | `esp32/tests/host/fakes/include/freertos/task.h` | — |
| A | `esp32/tests/host/fakes/include/host/ble_att.h` | — |
| A | `esp32/tests/host/fakes/include/host/ble_gap.h` | — |
| A | `esp32/tests/host/fakes/include/host/ble_gatt.h` | — |
| A | `esp32/tests/host/fakes/include/host/ble_hs.h` | — |
| A | `esp32/tests/host/fakes/include/host/ble_hs_mbuf.h` | — |
| A | `esp32/tests/host/fakes/include/host/ble_sm.h` | — |
| A | `esp32/tests/host/fakes/include/host/ble_store.h` | — |
| A | `esp32/tests/host/fakes/include/lvgl.h` | — |
| A | `esp32/tests/host/fakes/include/nimble/nimble_port.h` | — |
| A | `esp32/tests/host/fakes/include/nimble/nimble_port_freertos.h` | — |
| A | `esp32/tests/host/fakes/include/os/os_mbuf.h` | — |
| A | `esp32/tests/host/fakes/include/services/gap/ble_svc_gap.h` | — |
| A | `esp32/tests/host/lvgl_timer_ownership_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/spiffs_mount_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/spiffs_reclaim_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/storage_adapter_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/task_runtime_command_router_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_animation_core_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_animation_package_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_animation_player_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_ble_disconnect_recovery_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_ble_fence_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_ble_notify_guard_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_ble_transport_readiness_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_ble_transport_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_bsp_image_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_catalog_task_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_io_auth_loss_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_io_radio_start_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_io_reset_guard_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_io_shutdown_guard_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_io_worker_projection_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_owner_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_projection_normalizer_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_protocol_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_rebind_journal_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_rebind_protocol_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_rebind_service_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_rebind_session_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_rebind_worker_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_repository_test.c` | 未进入固件编译 |
| A | `esp32/tests/host/wallpaper_transfer_service_test.c` | 未进入固件编译 |
| A | `esp32/tests/integration/eegf-bank.test.ps1` | — |
| A | `esp32/tests/integration/eegf-conformance.test.ps1` | — |
| A | `esp32/tests/integration/eegf/CMakeLists.txt` | — |
| A | `esp32/tests/integration/eegf/bank_test.c` | 未进入固件编译 |
| A | `esp32/tests/integration/eegf/fixture_reader.c` | 未进入固件编译 |
| A | `esp32/tests/integration/eegf/shims/esp_err.h` | — |
| A | `esp32/tests/integration/eegf/shims/esp_log.h` | — |
| A | `esp32/tests/integration/eegf/shims/esp_partition.h` | — |
| A | `esp32/tests/integration/eegf_conformance.py` | — |
| A | `esp32/tests/integration/main-ui.test.ps1` | — |
| A | `esp32/tests/integration/retained-business.test.ps1` | — |
| A | `esp32/tests/porting/i18n-generator.test.ps1` | — |
| A | `esp32/tests/porting/source-integrity.test.ps1` | — |
| A | `esp32/tests/porting/wallpaper-animation-conformance.test.ps1` | — |
| A | `esp32/tests/run-tests.ps1` | — |
| A | `esp32/tests/workflow/build-contract.test.ps1` | — |
| A | `esp32/tests/workflow/device-safety.test.ps1` | — |
| A | `esp32/tests/workflow/environment-contract.test.ps1` | — |
| A | `esp32/tests/workflow/ota-flash-plan.test.ps1` | — |
| A | `esp32/tests/workflow/profile-validation.test.ps1` | — |
| A | `esp32/tools/README.md` | — |
| A | `esp32/tools/bootstrap.ps1` | — |
| A | `esp32/tools/build.ps1` | — |
| A | `esp32/tools/common.ps1` | — |
| A | `esp32/tools/debug.ps1` | — |
| A | `esp32/tools/doctor.ps1` | — |
| A | `esp32/tools/flash.ps1` | — |
| A | `esp32/tools/font_storage_tests/CMakeLists.txt` | — |
| A | `esp32/tools/font_storage_tests/lv_conf.h` | — |
| A | `esp32/tools/font_storage_tests/test_font_concurrency.cpp` | 未进入固件编译 |
| A | `esp32/tools/font_storage_tests/test_font_init_failure.c` | 未进入固件编译 |
| A | `esp32/tools/font_storage_tests/test_font_storage.c` | 未进入固件编译 |
| A | `esp32/tools/fonts/README.md` | — |
| A | `esp32/tools/generate_app_visual_fonts.ps1` | — |
| M | `esp32/tools/generate_ui_fonts.ps1` | — |
| A | `esp32/tools/import-source.ps1` | — |
| A | `esp32/tools/monitor.ps1` | — |
| A | `esp32/tools/pack_app_fonts.py` | — |
| M | `esp32/tools/ui_tests/CMakeLists.txt` | — |
| M | `esp32/tools/ui_tests/lv_conf.h` | — |
| M | `esp32/tools/ui_tests/shims/app_bridge.h` | — |
| A | `esp32/tools/ui_tests/test_codex_visual.c` | 未进入固件编译 |
| A | `esp32/tools/ui_tests/test_menu_apps.c` | 未进入固件编译 |
| A | `esp32/tools/ui_tests/test_pomodoro_visual.c` | 未进入固件编译 |
| A | `esp32/tools/ui_tests/test_subapp_navigation.c` | 未进入固件编译 |
| M | `esp32/tools/ui_tests/test_ui.c` | 未进入固件编译 |
| A | `esp32/tools/ui_tests/test_weather_visual.c` | 未进入固件编译 |
| A | `esp32/tools/wallpaper-animation/README.md` | — |
| A | `esp32/tools/wallpaper-animation/ble_upload.ps1` | — |
| A | `esp32/tools/wallpaper-animation/eepa_conformance.py` | — |

> 2026-09-06 退役说明：本文的独立 Launcher、旧 UI apps/controllers、全局设置浮层、旧手势与专属资源描述属于历史记录；对应源码和纯 UI 测试已删除。现行入口与验证见 esp32/README.md，混合历史审计见 esp32/tests/historical/README.md。

# 最新 main 合并进度、分支独有内容与冲突清单

日期：2026-09-06。全部冲突与代码验证完成，本文随普通 merge 提交；验证见第 8 节。用户最终决定：UI/UX、动画完全采用 main，传输不支持则同步整改上位机。

## 1. 已纠正的远端引用

远端为 `git@github.com:No-Chicken/EEBadge.git`，工作树为
`C:/Users/landin/Desktop/kingham/EEBadge-fw-integration-main-dev`，工作分支为
`codex/integrate-main-dev-hybrid`。

本地 `remote.origin.fetch` 仅有 `+refs/heads/landin-dev:refs/remotes/origin/landin-dev`。
第一次 `git fetch origin main` 成功下载最新提交到 FETCH_HEAD，但未更新 origin/main。
此前据旧 origin/main 得出的“main 已完整合入、没有新框架”判断错误，旧版清单已由本文替换。

已用以下命令核对并刷新，未修改仓库 fetch 配置：

```powershell
git ls-remote origin refs/heads/main
git fetch origin refs/heads/main:refs/remotes/origin/main
```

最新 main 的标题为 `UI: 完善整体框架，加入用户操作`，提交时间为
`2026-09-05 21:43:10 +0800`。其后的引用比较为 `HEAD...origin/main = 183 32`。

- 固定 main：`f2dce4122837a525c0b93ac95444d2370748e1f5`；合并前 HEAD：`5cec7746689cb6ec81bcd0ff8170edbc12e006ed`；共同祖先：`8137385162698cc261f4cb12bd58c2bb821caca8`。

## 2. 当前实际 merge 状态

```powershell
git merge --no-commit --no-ff origin/main
```

- 已开始真实 merge，共出现 25 个文件冲突。
- 已处理全部 25 个文件冲突；当前没有 unmerged entries。main 的新增、修改及删除也已通过 Git 三方合并进入工作树/索引。
- 本报告随普通 merge 提交，保留两条父历史；没有 push、rebase、历史改写、擦除或烧录设备。
- `--no-commit` 用于整合期间保留检查点；冲突、测试、两板型构建及上位机整改完成后结束 merge。
- 构建清单包含 9 项受哈希保护的产物，最终 HEAD 的清单由构建 wrapper 重新签发。

## 3. 本分支多出来的能力

1. EEPA v2 未压缩 RGB565_LE 包格式、CRC 校验、三槽播放器和跨仓库固定 fixtures。
2. Wallpaper BLE Transfer v2：容量预检、分段传输、幂等提交、回滚、断连恢复。
3. Wallpaper owner/rebind：所有者记录、配对 journal、会话/通知 fencing、配对弹窗。
4. Wallpaper 素材 manifest/repository、SPIFFS 持久化、坏文件处理和异步 I/O worker。
5. Wallpaper 原有页面：浏览、删除、上传反馈、按访问创建的 runtime、缓存与显示 token 生命周期。
6. 独立 Launcher、app_registry、常驻根页、全局设置 Sheet、自定义 gesture router 和生命周期 observer。
7. Weather：随机 provider、领域状态、页面和动画；已接入 main 原天气占位菜单，保留随机 provider 并标明演示。
8. Pomodoro：计时状态、暂停/重置/时长设置及动画；本次保留业务并新增 main Menu Host 局部 View。
9. Codex Usage：离线 provider、缓存、格式化与页面；本次保留业务并新增 main Menu Host 局部 View。
10. app runtime、typed command/state、导航队列与 APP 状态路由。
11. eebadge_v1 / eebadge_s3 双 profile、CST820/CST9217 选择、显示诊断与安全 wrapper。
12. source-lock/source-map、字体/静态资源、Host fake、架构门禁和原有回归。
13. 历史设计/计划/协议/报告。旧 EEPA 契约仅保留历史；本轮运行时按用户最终决定采用 main EEGF/EENV。

完整文件级比较在第 7 节：只描述合并前 HEAD 相对最新 main 的端点树差异，不把 merge 中间态当作最终产品。

最终处理对应上述序号：

| 能力项 | 当前处理 |
| --- | --- |
| 1–6 旧 EEPA、传输/配对、SPIFFS、Wallpaper、独立 Launcher | 源码和旧 fixtures 留存；旧运行时不编入。展示、动画、传输、素材存储均由 main 接管 |
| 7 Weather | 保留随机业务状态，替换 main 天气占位 View；展示明确标记演示 |
| 8 Pomodoro | 保留计时/暂停/重置/时长设置，使用 main 控件和 KEY 返回 |
| 9 Codex Usage | 保留离线 provider、用量展示、刷新/翻页，明确标记演示 |
| 10 业务调度/typed event | 保留 typed state/command；新增三业务单一任务，旧 Wallpaper/nav runtime 不启动 |
| 11 双板型/BSP/wrapper | 保留 profile 与诊断，采用 main 显示缓冲及双 OTA 布局，wrapper 验证四个实际烧录文件 |
| 12 工具/资源/测试 | 保留可用工具与领域断言；main 字体/资源与真实 LVGL 为现行标准，旧 UI 架构断言归入 legacy |
| 13 文档/报告 | 历史记录保留，旧协议与架构入口已标注被当前合同取代 |

合并前缺失的 104 个 main 文件已全部存在于当前树；无冲突内容由 Git 三方合并补齐。存在语义冲突的内容按第 5 节选择唯一运行时，不能把文件存在等同于必须一起编译。

## 4. 已采用的 main 框架

- `lv_lib_pm.c/.h` 使用 main 原版：四字段页面描述、方向 API、旧页 destroy 在新页 build 前执行。
- `lv_lib_sheet.c/.h` 使用 main 原版：TOP/HOME/BOTTOM 三位置及 LVGL 原生跟手/吸附。
- Home panel、Settings 采用 main 新目录内页面；Startup 采用 main 的 `startup -> home`。
- main README、UI README、UI Kconfig 已选用 main。
- app_bridge 继续通过独立事件头定义事件，追加 main 的 APP_EVT_ASSETS_CHANGED，未重编号既有事件或 wire command。
- main Menu model/root/host、统一传输 View、ui_input、语言处理、素材选择器、充电与关机页已由 merge 带入。
- `.gitignore` 合并双方忽略规则；V1 board 保留 profile 宏并加入 main 的 PMIC IRQ 开关。
- BSP 依赖文件保留 profile 限定的触摸依赖，保留 main 的 PMIC 依赖说明；字体角色采用 main，包含 MENU_TITLE role。

Weather、Pomodoro、Codex Usage 已完成 main Menu Host 接线，统一 KEY 返回、局部 View 生命周期、控件与语言通知；旧业务页面源码仅作历史保留。四种 main 字号按原 Deng.ttf 生成流程扩充新增词条，真实 LVGL 测试检查全部语言字形覆盖。

## 5. 即使 Git 没有报冲突，也必须处理的兼容性冲突

| 边界 | main 实现 | 本分支实现 | 具体影响 |
| --- | --- | --- | --- |
| 动画 wire contract | EEGF v2，MJPEG / zlib(RGB565LE) | EEPA v2，仅未压缩 RGB565_LE | 魔数、目录、解码和上传端完全不同，不能称为同一 v2；新增 gif_player/编码工具不能直接启用并同时声称 v2-only |
| BLE host 所有权 | ble_ota 自行 nimble_port_init/stop/deinit | wallpaper_ble_transport 拥有 NimBLE 生命周期及安全配对 | 共用控制器却各自启动/停止；不能仅把两个组件一起编译并开放入口 |
| storage 格式 | asset_store 使用名为 storage 的裸分区，直接擦写目录扇区 | eebadge_storage 将同名 storage 挂为 SPIFFS | 两套写入者会覆盖彼此，必须选择唯一格式或明确隔离分区 |
| 16 MiB 分区 | NVS 0x4000，2 MiB ota_0 + 2 MiB ota_1，11 MiB 裸素材区 | NVS 0x6000，8 MiB factory，7 MiB SPIFFS | 已安装分支 app 约 4.37 MB，不能假定可装进 main 的 2 MiB OTA 槽；新的容量需实际链接确定 |
| 页面生命周期 | destroy 在换屏前执行，widget 由 LVGL 动画后释放 | Wallpaper controller/runtime 有隐藏 source、回收 frame/cache、session closer 等逻辑 | 不能原样接入新 destroy 时机造成退场控件引用失效；需按 main 全局页/局部 View 所有权适配 |
| Launcher/其他 APP | Launcher 角色是 Home 的 BOTTOM Menu，子页 ui_menu_host_push/pop | 独立常驻 Launcher，APP 全局注册，长按退出、自定义手势 | 按用户要求采用 main；业务状态保留在 controller/domain，返回改为统一 KEY 分层路径 |
| Wallpaper 主交互 | 分类滑动，长按图片/动图切换，KEY 双击多选删除，纯 Home 锁定 | 单一 Wallpaper APP，旧下拉删除、长按返回、全局顶层设置 | 不能保留旧交互入口并称已统一；最终直接采用 main EEGF Home/动画展示及素材管理界面 |
| 字体与静态图 | 更新 iconfont/CJK；移除三张编译期图片 | builtin registry、旧 icon 字体清单、锁定字体与测试 | Git 自动删图不代表 registry/CMake 已适配，需同步资源来源和测试 |
| 生成文件 | main 新增 i18n/lv_i18n.c/.h | 原有配置阶段生成 common/lv_i18n.c/.h | 需确保构建只使用一个生成来源与 include 路径 |
| 设置持久化 | NVS int/string，新增语言持久化与 OTA mark-valid | NVS adapter、旧设置迁移和失败时 RAM 降级 | 应保留 main 功能并选定一致的持久化所有权，不能保留混合冲突块 |
| 构建与测试 | main 新增真实 LVGL tools/ui_tests、OTA/素材组件 | 原有 tests 明确断言 resident Launcher、旧 Sheet、8 MiB factory、全屏 PSRAM buffers | 需要用 main 的契约替换已过时 UI 断言，保留协议/配对/存储等仍适用测试，不能靠删除失败测试通过 |

用户最终已明确完全采用 main UI/UX、动画，并同步修改上位机。上述冲突已按以下取舍解决：

- 动画、BLE、素材存储采用 main `gif_player` / `ble_ota` / `asset_store` 单一所有者；旧 EEPA/SPIFFS Wallpaper worker、配对/rebind 运行时不进入编译闭包。旧代码与 fixtures 不删除，亦不代表新固件支持。
- main 16/32 MiB 双 OTA 槽布局为准，构建与烧录 wrapper 解析真实分区表，验证 bootloader、partition table、otadata、ota_0 四项偏移和槽容量。构建成功才可确认实际镜像尺寸。
- BSP 使用 main 80 MHz、32 行内部 SRAM 双缓冲，保留双 profile 引脚/触摸选择与公开诊断接口；停编旧自定义分配器。
- 设置和入口直接采用 main；i18n 仍由 CSV 在配置期生成到 common，编译闭包只有一份生成实现。
- 当前 `Suite all` / `main` 验证真实 LVGL、服务、EEGF、保留业务与 profile/OTA wrapper。旧目录全选及旧产品拓扑断言保留为 `Suite legacy` 历史审计；没有删除旧断言，合并前的 35/35 不用于证明新产品。

## 6. 25 个 Git 冲突的处理状态

| 文件 | 状态 |
| --- | --- |
| `esp32/.gitignore` | 已解决；见第 4 节 |
| `esp32/README.md` | 已解决；见第 4 节 |
| `esp32/components/app_bridge/include/app_bridge.h` | 已解决：保留独立事件头及既有数值，追加 main 的 APP_EVT_ASSETS_CHANGED，避免重复定义 |
| `esp32/components/bsp_eebadge/boards/eebadge_v1/board.h` | 已解决；见第 4 节 |
| `esp32/components/bsp_eebadge/bsp_display.c` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/components/bsp_eebadge/idf_component.yml` | 已解决；见第 4 节 |
| `esp32/components/svc/CMakeLists.txt` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/components/svc/svc_settings.c` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/components/ui/CMakeLists.txt` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/components/ui/Kconfig` | 已解决；见第 4 节 |
| `esp32/components/ui/README.md` | 已解决；见第 4 节 |
| `esp32/components/ui/common/lv_lib_pm.c` | 已解决；见第 4 节 |
| `esp32/components/ui/common/lv_lib_pm.h` | 已解决；见第 4 节 |
| `esp32/components/ui/common/lv_lib_sheet.c` | 已解决；见第 4 节 |
| `esp32/components/ui/common/lv_lib_sheet.h` | 已解决；见第 4 节 |
| `esp32/components/ui/fonts/ui_fonts.h` | 已解决；见第 4 节 |
| `esp32/components/ui/images/ui_images.h` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/components/ui/pages/home/ui_page_home_panel.c` | 已解决；见第 4 节 |
| `esp32/components/ui/pages/home/ui_page_home_panel.h` | 已解决；见第 4 节 |
| `esp32/components/ui/pages/settings/ui_page_settings.c` | 已解决；见第 4 节 |
| `esp32/components/ui/pages/settings/ui_page_settings.h` | 已解决；见第 4 节 |
| `esp32/components/ui/ui.c` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/main/CMakeLists.txt` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/main/main.c` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |
| `esp32/sdkconfig.defaults` | 已解决：main 为准，具体见第 4、5 节与下方最终取舍 |

## 7. 分支相对最新 main 的逐文件差异

总计 548 项，A=394，D=104，M=50。命令：`git diff --no-renames --name-status origin/main HEAD`。
A：仅本分支存在；M：双方同路径内容不同；D：main 有、本分支无。这里关闭 rename 检测以逐路径列出缺失与新增；D 不等于可以无条件复制。

| 序号 | 状态 | 文件 |
| --- | --- | --- |
| 1 | A | `.gitattributes` |
| 2 | A | `.gitignore` |
| 3 | A | `.superpowers/sdd/progress.md` |
| 4 | A | `.superpowers/sdd/task-5-report.md` |
| 5 | A | `.superpowers/sdd/task-6-report.md` |
| 6 | A | `.superpowers/sdd/task-7-report.md` |
| 7 | A | `.superpowers/sdd/task-8-report.md` |
| 8 | A | `.superpowers/sdd/uncompressed-animation-task-5-report.md` |
| 9 | A | `.superpowers/sdd/uncompressed-animation-task-6-report.md` |
| 10 | A | `.superpowers/sdd/uncompressed-animation-task-7-report.md` |
| 11 | A | `docs/architecture/firmware-architecture.md` |
| 12 | A | `docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md` |
| 13 | A | `docs/handover/2026-08-11-main-dev-hybrid-integration.md` |
| 14 | A | `docs/handover/2026-08-29-main-base-beyond-integration.md` |
| 15 | A | `docs/protocols/wallpaper-animation-package-v2.md` |
| 16 | A | `docs/protocols/wallpaper-rebind-v1.md` |
| 17 | A | `docs/protocols/wallpaper-storage-info-v1.md` |
| 18 | A | `docs/protocols/wallpaper-transfer-v1.md` |
| 19 | A | `docs/protocols/wallpaper-transfer-v2.md` |
| 20 | A | `docs/reports/2026-07-25-firmware-migration-report.md` |
| 21 | A | `docs/reports/2026-08-25-wallpaper-animation-stage-verification.md` |
| 22 | A | `docs/superpowers/plans/2026-07-25-eebadge-firmware-migration.md` |
| 23 | A | `docs/superpowers/plans/2026-07-25-pomodoro-simulator-restoration.md` |
| 24 | A | `docs/superpowers/plans/2026-07-25-simulator-interaction-parity.md` |
| 25 | A | `docs/superpowers/plans/2026-07-25-wallpaper-ble-flash.md` |
| 26 | A | `docs/superpowers/plans/2026-07-25-weather-session-random-provider.md` |
| 27 | A | `docs/superpowers/plans/2026-07-26-pomodoro-progress-animation-fix.md` |
| 28 | A | `docs/superpowers/plans/2026-07-26-weather-hold-exit.md` |
| 29 | A | `docs/superpowers/plans/2026-07-27-spiffs-blank-partition-bootstrap.md` |
| 30 | A | `docs/superpowers/plans/2026-08-07-animated-wallpaper.md` |
| 31 | A | `docs/superpowers/plans/2026-08-09-wallpaper-rebind.md` |
| 32 | A | `docs/superpowers/plans/2026-08-11-main-dev-hybrid-integration.md` |
| 33 | A | `docs/superpowers/plans/2026-08-15-launcher-root-single-wallpaper.md` |
| 34 | A | `docs/superpowers/plans/2026-08-15-wallpaper-root-global-settings.md` |
| 35 | A | `docs/superpowers/plans/2026-08-16-wallpaper-single-owner-navigation.md` |
| 36 | A | `docs/superpowers/plans/2026-08-23-wallpaper-idempotent-dedup-stack-budget.md` |
| 37 | A | `docs/superpowers/plans/2026-08-23-wallpaper-page-details-auto-hide.md` |
| 38 | A | `docs/superpowers/plans/2026-08-30-uncompressed-animated-wallpaper-firmware.md` |
| 39 | A | `docs/superpowers/specs/2026-07-25-eebadge-firmware-migration-design.md` |
| 40 | A | `docs/superpowers/specs/2026-07-25-pomodoro-simulator-restoration-design.md` |
| 41 | A | `docs/superpowers/specs/2026-07-25-simulator-interaction-parity-design.md` |
| 42 | A | `docs/superpowers/specs/2026-07-25-wallpaper-ble-flash-design.md` |
| 43 | A | `docs/superpowers/specs/2026-07-25-weather-session-random-provider-design.md` |
| 44 | A | `docs/superpowers/specs/2026-07-26-weather-hold-exit-design.md` |
| 45 | A | `docs/superpowers/specs/2026-08-07-animated-wallpaper-design.md` |
| 46 | A | `docs/superpowers/specs/2026-08-09-wallpaper-rebind-design.md` |
| 47 | A | `docs/superpowers/specs/2026-08-11-main-dev-hybrid-integration-design.md` |
| 48 | A | `docs/superpowers/specs/2026-08-15-launcher-root-single-wallpaper-design.md` |
| 49 | A | `docs/superpowers/specs/2026-08-15-wallpaper-root-global-settings-design.md` |
| 50 | A | `docs/superpowers/specs/2026-08-16-wallpaper-single-owner-navigation-design.md` |
| 51 | A | `docs/superpowers/specs/2026-08-23-wallpaper-idempotent-dedup-stack-budget-design.md` |
| 52 | A | `docs/superpowers/specs/2026-08-23-wallpaper-page-details-auto-hide-design.md` |
| 53 | A | `docs/superpowers/specs/2026-08-30-uncompressed-animated-wallpaper-design.md` |
| 54 | M | `esp32/.gitignore` |
| 55 | M | `esp32/CMakeLists.txt` |
| 56 | M | `esp32/README.md` |
| 57 | D | `esp32/assets/anim.gif` |
| 58 | D | `esp32/assets/cat1.gif` |
| 59 | D | `esp32/assets/dance.gif` |
| 60 | D | `esp32/assets/demopic1.png` |
| 61 | D | `esp32/assets/demopic2.png` |
| 62 | D | `esp32/assets/demopic3.png` |
| 63 | D | `esp32/assets/dog1.gif` |
| 64 | D | `esp32/assets/原型.png` |
| 65 | A | `esp32/cmake/eebadge_profile.cmake` |
| 66 | M | `esp32/components/app/CMakeLists.txt` |
| 67 | M | `esp32/components/app/app.c` |
| 68 | A | `esp32/components/app/domain/codex_usage/codex_usage_cache.c` |
| 69 | A | `esp32/components/app/domain/codex_usage/codex_usage_cache.h` |
| 70 | A | `esp32/components/app/domain/codex_usage/codex_usage_format.c` |
| 71 | A | `esp32/components/app/domain/codex_usage/codex_usage_format.h` |
| 72 | A | `esp32/components/app/domain/codex_usage/codex_usage_model.h` |
| 73 | A | `esp32/components/app/domain/codex_usage/codex_usage_state.c` |
| 74 | A | `esp32/components/app/domain/codex_usage/codex_usage_state.h` |
| 75 | A | `esp32/components/app/domain/pomodoro/pomodoro_state.c` |
| 76 | A | `esp32/components/app/domain/pomodoro/pomodoro_state.h` |
| 77 | A | `esp32/components/app/domain/wallpaper/wallpaper_state.c` |
| 78 | A | `esp32/components/app/domain/wallpaper/wallpaper_state.h` |
| 79 | A | `esp32/components/app/domain/weather/weather_cache.c` |
| 80 | A | `esp32/components/app/domain/weather/weather_cache.h` |
| 81 | A | `esp32/components/app/domain/weather/weather_content.c` |
| 82 | A | `esp32/components/app/domain/weather/weather_content.h` |
| 83 | A | `esp32/components/app/domain/weather/weather_model.h` |
| 84 | A | `esp32/components/app/domain/weather/weather_scene.c` |
| 85 | A | `esp32/components/app/domain/weather/weather_scene.h` |
| 86 | A | `esp32/components/app/domain/weather/weather_state.c` |
| 87 | A | `esp32/components/app/domain/weather/weather_state.h` |
| 88 | M | `esp32/components/app/include/app.h` |
| 89 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.c` |
| 90 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.h` |
| 91 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_fence.c` |
| 92 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_fence.h` |
| 93 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.c` |
| 94 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.h` |
| 95 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c` |
| 96 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h` |
| 97 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.c` |
| 98 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.h` |
| 99 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.c` |
| 100 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.h` |
| 101 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c` |
| 102 | A | `esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.h` |
| 103 | A | `esp32/components/app/providers/demo/codex_usage/codex_usage_service_fake.c` |
| 104 | A | `esp32/components/app/providers/demo/codex_usage/codex_usage_service_fake.h` |
| 105 | A | `esp32/components/app/providers/random/weather/weather_random_esp32.c` |
| 106 | A | `esp32/components/app/providers/random/weather/weather_service_random.c` |
| 107 | A | `esp32/components/app/providers/random/weather/weather_service_random.h` |
| 108 | A | `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.c` |
| 109 | A | `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.h` |
| 110 | A | `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c` |
| 111 | A | `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.h` |
| 112 | A | `esp32/components/app/services/wallpaper/wallpaper_io_auth_loss.c` |
| 113 | A | `esp32/components/app/services/wallpaper/wallpaper_io_auth_loss.h` |
| 114 | A | `esp32/components/app/services/wallpaper/wallpaper_io_radio_start.c` |
| 115 | A | `esp32/components/app/services/wallpaper/wallpaper_io_radio_start.h` |
| 116 | A | `esp32/components/app/services/wallpaper/wallpaper_io_reset_guard.c` |
| 117 | A | `esp32/components/app/services/wallpaper/wallpaper_io_reset_guard.h` |
| 118 | A | `esp32/components/app/services/wallpaper/wallpaper_io_shutdown_guard.c` |
| 119 | A | `esp32/components/app/services/wallpaper/wallpaper_io_shutdown_guard.h` |
| 120 | A | `esp32/components/app/services/wallpaper/wallpaper_io_worker.c` |
| 121 | A | `esp32/components/app/services/wallpaper/wallpaper_io_worker.h` |
| 122 | A | `esp32/components/app/services/wallpaper/wallpaper_io_worker_projection.c` |
| 123 | A | `esp32/components/app/services/wallpaper/wallpaper_io_worker_projection.h` |
| 124 | A | `esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.c` |
| 125 | A | `esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.h` |
| 126 | A | `esp32/components/app/services/wallpaper/wallpaper_protocol.c` |
| 127 | A | `esp32/components/app/services/wallpaper/wallpaper_protocol.h` |
| 128 | A | `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.c` |
| 129 | A | `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.h` |
| 130 | A | `esp32/components/app/services/wallpaper/wallpaper_rebind_service.c` |
| 131 | A | `esp32/components/app/services/wallpaper/wallpaper_rebind_service.h` |
| 132 | A | `esp32/components/app/services/wallpaper/wallpaper_rebind_session.c` |
| 133 | A | `esp32/components/app/services/wallpaper/wallpaper_rebind_session.h` |
| 134 | A | `esp32/components/app/services/wallpaper/wallpaper_transfer_service.c` |
| 135 | A | `esp32/components/app/services/wallpaper/wallpaper_transfer_service.h` |
| 136 | A | `esp32/components/app/tasks/task_codex_usage.c` |
| 137 | A | `esp32/components/app/tasks/task_codex_usage.h` |
| 138 | M | `esp32/components/app/tasks/task_pmic.c` |
| 139 | A | `esp32/components/app/tasks/task_pomodoro.c` |
| 140 | A | `esp32/components/app/tasks/task_pomodoro.h` |
| 141 | A | `esp32/components/app/tasks/task_runtime.c` |
| 142 | A | `esp32/components/app/tasks/task_runtime.h` |
| 143 | A | `esp32/components/app/tasks/task_runtime_command_router.c` |
| 144 | A | `esp32/components/app/tasks/task_runtime_command_router.h` |
| 145 | A | `esp32/components/app/tasks/task_wallpaper.c` |
| 146 | A | `esp32/components/app/tasks/task_wallpaper.h` |
| 147 | A | `esp32/components/app/tasks/task_weather.c` |
| 148 | A | `esp32/components/app/tasks/task_weather.h` |
| 149 | M | `esp32/components/app_bridge/CMakeLists.txt` |
| 150 | M | `esp32/components/app_bridge/app_bridge.c` |
| 151 | M | `esp32/components/app_bridge/include/app_bridge.h` |
| 152 | A | `esp32/components/app_bridge/include/eebadge/events/app_event_ids.h` |
| 153 | A | `esp32/components/app_bridge/include/eebadge/events/ui_command.h` |
| 154 | A | `esp32/components/app_bridge/include/eebadge/events/ui_state.h` |
| 155 | A | `esp32/components/app_bridge/include/eebadge/events/wallpaper_navigation.h` |
| 156 | A | `esp32/components/app_bridge/wallpaper_navigation.c` |
| 157 | D | `esp32/components/asset_store/CMakeLists.txt` |
| 158 | D | `esp32/components/asset_store/README.md` |
| 159 | D | `esp32/components/asset_store/asset_store.c` |
| 160 | D | `esp32/components/asset_store/include/asset_store.h` |
| 161 | D | `esp32/components/ble_ota/BLE_PROTOCOL.md` |
| 162 | D | `esp32/components/ble_ota/CMakeLists.txt` |
| 163 | D | `esp32/components/ble_ota/ble_ota.c` |
| 164 | D | `esp32/components/ble_ota/include/ble_ota.h` |
| 165 | M | `esp32/components/bsp_eebadge/CMakeLists.txt` |
| 166 | M | `esp32/components/bsp_eebadge/Kconfig` |
| 167 | M | `esp32/components/bsp_eebadge/boards/board_select.h` |
| 168 | A | `esp32/components/bsp_eebadge/boards/eebadge_s3/board.h` |
| 169 | M | `esp32/components/bsp_eebadge/boards/eebadge_v1/board.h` |
| 170 | M | `esp32/components/bsp_eebadge/bsp_audio.c` |
| 171 | M | `esp32/components/bsp_eebadge/bsp_display.c` |
| 172 | A | `esp32/components/bsp_eebadge/bsp_display_mask.c` |
| 173 | A | `esp32/components/bsp_eebadge/bsp_lvgl_memory.c` |
| 174 | M | `esp32/components/bsp_eebadge/bsp_pmic.cpp` |
| 175 | M | `esp32/components/bsp_eebadge/bsp_private.h` |
| 176 | M | `esp32/components/bsp_eebadge/bsp_rtc.c` |
| 177 | A | `esp32/components/bsp_eebadge/bsp_selftest.c` |
| 178 | A | `esp32/components/bsp_eebadge/bsp_wallpaper_image.c` |
| 179 | M | `esp32/components/bsp_eebadge/idf_component.yml` |
| 180 | M | `esp32/components/bsp_eebadge/include/bsp_display.h` |
| 181 | A | `esp32/components/bsp_eebadge/include/bsp_display_mask.h` |
| 182 | M | `esp32/components/bsp_eebadge/include/bsp_eebadge.h` |
| 183 | M | `esp32/components/bsp_eebadge/include/bsp_pmic.h` |
| 184 | A | `esp32/components/bsp_eebadge/include/bsp_selftest.h` |
| 185 | A | `esp32/components/bsp_eebadge/include/bsp_wallpaper_image.h` |
| 186 | A | `esp32/components/eebadge_storage/CMakeLists.txt` |
| 187 | A | `esp32/components/eebadge_storage/include/eebadge/storage.h` |
| 188 | A | `esp32/components/eebadge_storage/include/eebadge/storage_nvs_migration.h` |
| 189 | A | `esp32/components/eebadge_storage/storage_nvs.c` |
| 190 | A | `esp32/components/eebadge_storage/storage_spiffs.c` |
| 191 | A | `esp32/components/eebadge_storage/storage_spiffs_reclaim.c` |
| 192 | A | `esp32/components/eebadge_touch_cst820/CMakeLists.txt` |
| 193 | A | `esp32/components/eebadge_touch_cst820/idf_component.yml` |
| 194 | A | `esp32/components/esp_lcd_touch_cst9217/CMakeLists.txt` |
| 195 | A | `esp32/components/esp_lcd_touch_cst9217/LICENSE` |
| 196 | A | `esp32/components/esp_lcd_touch_cst9217/esp_lcd_touch_cst9217.c` |
| 197 | A | `esp32/components/esp_lcd_touch_cst9217/idf_component.yml` |
| 198 | A | `esp32/components/esp_lcd_touch_cst9217/include/esp_lcd_touch_cst9217.h` |
| 199 | D | `esp32/components/gif_player/CMakeLists.txt` |
| 200 | D | `esp32/components/gif_player/README.md` |
| 201 | D | `esp32/components/gif_player/gif_bank.c` |
| 202 | D | `esp32/components/gif_player/gif_player.c` |
| 203 | D | `esp32/components/gif_player/include/gif_bank.h` |
| 204 | D | `esp32/components/gif_player/include/gif_player.h` |
| 205 | M | `esp32/components/svc/CMakeLists.txt` |
| 206 | D | `esp32/components/svc/include/svc_assets.h` |
| 207 | D | `esp32/components/svc/include/svc_ota.h` |
| 208 | M | `esp32/components/svc/include/svc_settings.h` |
| 209 | D | `esp32/components/svc/svc_assets.c` |
| 210 | D | `esp32/components/svc/svc_assets_internal.h` |
| 211 | D | `esp32/components/svc/svc_ota.c` |
| 212 | M | `esp32/components/svc/svc_settings.c` |
| 213 | M | `esp32/components/ui/CMakeLists.txt` |
| 214 | D | `esp32/components/ui/Kconfig` |
| 215 | M | `esp32/components/ui/README.md` |
| 216 | A | `esp32/components/ui/animations/codex_usage/codex_usage_animation.c` |
| 217 | A | `esp32/components/ui/animations/codex_usage/codex_usage_animation.h` |
| 218 | A | `esp32/components/ui/animations/common/page_transition.c` |
| 219 | A | `esp32/components/ui/animations/common/page_transition.h` |
| 220 | A | `esp32/components/ui/animations/pomodoro/pomodoro_animation.c` |
| 221 | A | `esp32/components/ui/animations/pomodoro/pomodoro_animation.h` |
| 222 | A | `esp32/components/ui/animations/weather/weather_animation.c` |
| 223 | A | `esp32/components/ui/animations/weather/weather_animation.h` |
| 224 | A | `esp32/components/ui/apps/codex_usage/codex_usage_app.c` |
| 225 | A | `esp32/components/ui/apps/codex_usage/codex_usage_app.h` |
| 226 | A | `esp32/components/ui/apps/codex_usage/codex_usage_controller.c` |
| 227 | A | `esp32/components/ui/apps/codex_usage/codex_usage_controller.h` |
| 228 | A | `esp32/components/ui/apps/codex_usage/codex_usage_view.c` |
| 229 | A | `esp32/components/ui/apps/codex_usage/codex_usage_view.h` |
| 230 | A | `esp32/components/ui/apps/pomodoro/pomodoro_app.c` |
| 231 | A | `esp32/components/ui/apps/pomodoro/pomodoro_app.h` |
| 232 | A | `esp32/components/ui/apps/pomodoro/pomodoro_controller.c` |
| 233 | A | `esp32/components/ui/apps/pomodoro/pomodoro_controller.h` |
| 234 | A | `esp32/components/ui/apps/pomodoro/pomodoro_view.c` |
| 235 | A | `esp32/components/ui/apps/pomodoro/pomodoro_view.h` |
| 236 | A | `esp32/components/ui/apps/wallpaper/wallpaper_app.c` |
| 237 | A | `esp32/components/ui/apps/wallpaper/wallpaper_app.h` |
| 238 | A | `esp32/components/ui/apps/wallpaper/wallpaper_controller.c` |
| 239 | A | `esp32/components/ui/apps/wallpaper/wallpaper_controller.h` |
| 240 | A | `esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c` |
| 241 | A | `esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.h` |
| 242 | A | `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c` |
| 243 | A | `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h` |
| 244 | A | `esp32/components/ui/apps/wallpaper/wallpaper_surface.c` |
| 245 | A | `esp32/components/ui/apps/wallpaper/wallpaper_surface.h` |
| 246 | A | `esp32/components/ui/apps/wallpaper/wallpaper_view.c` |
| 247 | A | `esp32/components/ui/apps/wallpaper/wallpaper_view.h` |
| 248 | A | `esp32/components/ui/apps/weather/weather_app.c` |
| 249 | A | `esp32/components/ui/apps/weather/weather_app.h` |
| 250 | A | `esp32/components/ui/apps/weather/weather_controller.c` |
| 251 | A | `esp32/components/ui/apps/weather/weather_controller.h` |
| 252 | A | `esp32/components/ui/apps/weather/weather_view.c` |
| 253 | A | `esp32/components/ui/apps/weather/weather_view.h` |
| 254 | A | `esp32/components/ui/assets/assets-lock.json` |
| 255 | A | `esp32/components/ui/assets/wallpaper/source/eepaki_builtin.png` |
| 256 | A | `esp32/components/ui/assets/wallpaper/tools/generate_wallpaper_asset.ps1` |
| 257 | A | `esp32/components/ui/assets/wallpaper/wallpaper_asset_registry.c` |
| 258 | A | `esp32/components/ui/assets/wallpaper/wallpaper_asset_registry.h` |
| 259 | A | `esp32/components/ui/assets/wallpaper/wallpaper_assets.c` |
| 260 | A | `esp32/components/ui/assets/wallpaper/wallpaper_assets.h` |
| 261 | A | `esp32/components/ui/assets/weather/weather_paper_assets.c` |
| 262 | A | `esp32/components/ui/assets/weather/weather_paper_assets.h` |
| 263 | A | `esp32/components/ui/common/app_registry.c` |
| 264 | A | `esp32/components/ui/common/app_registry.h` |
| 265 | A | `esp32/components/ui/common/gesture_router.c` |
| 266 | A | `esp32/components/ui/common/gesture_router.h` |
| 267 | M | `esp32/components/ui/common/lv_lib_animation.c` |
| 268 | M | `esp32/components/ui/common/lv_lib_animation.h` |
| 269 | M | `esp32/components/ui/common/lv_lib_pm.c` |
| 270 | M | `esp32/components/ui/common/lv_lib_pm.h` |
| 271 | M | `esp32/components/ui/common/lv_lib_sheet.c` |
| 272 | M | `esp32/components/ui/common/lv_lib_sheet.h` |
| 273 | D | `esp32/components/ui/common/ui_asset_picker.c` |
| 274 | D | `esp32/components/ui/common/ui_asset_picker.h` |
| 275 | D | `esp32/components/ui/common/ui_language.c` |
| 276 | D | `esp32/components/ui/common/ui_language.h` |
| 277 | A | `esp32/components/ui/common/ui_metrics.c` |
| 278 | A | `esp32/components/ui/common/ui_metrics.h` |
| 279 | M | `esp32/components/ui/common/ui_notify.h` |
| 280 | A | `esp32/components/ui/common/ui_page_lifecycle.c` |
| 281 | A | `esp32/components/ui/common/ui_page_lifecycle.h` |
| 282 | D | `esp32/components/ui/common/ui_wallpaper.c` |
| 283 | D | `esp32/components/ui/common/ui_wallpaper.h` |
| 284 | A | `esp32/components/ui/fonts/corpus/codex-usage-ui-corpus-v1.txt` |
| 285 | A | `esp32/components/ui/fonts/corpus/launcher-ui-corpus-v1.txt` |
| 286 | A | `esp32/components/ui/fonts/corpus/weather-ui-corpus-v2.txt` |
| 287 | A | `esp32/components/ui/fonts/eepaki_font_12.c` |
| 288 | A | `esp32/components/ui/fonts/eepaki_font_16.c` |
| 289 | A | `esp32/components/ui/fonts/eepaki_font_18.c` |
| 290 | A | `esp32/components/ui/fonts/eepaki_font_20.c` |
| 291 | A | `esp32/components/ui/fonts/eepaki_font_22.c` |
| 292 | A | `esp32/components/ui/fonts/eepaki_font_28.c` |
| 293 | A | `esp32/components/ui/fonts/eepaki_font_36.c` |
| 294 | A | `esp32/components/ui/fonts/eepaki_font_38.c` |
| 295 | A | `esp32/components/ui/fonts/eepaki_font_58.c` |
| 296 | A | `esp32/components/ui/fonts/eepaki_fonts.c` |
| 297 | A | `esp32/components/ui/fonts/eepaki_fonts.h` |
| 298 | A | `esp32/components/ui/fonts/font-lock.json` |
| 299 | M | `esp32/components/ui/fonts/font_cjk_18.c` |
| 300 | M | `esp32/components/ui/fonts/font_cjk_24.c` |
| 301 | M | `esp32/components/ui/fonts/font_cjk_36.c` |
| 302 | D | `esp32/components/ui/fonts/font_cjk_48.c` |
| 303 | A | `esp32/components/ui/fonts/font_icon_28.c` |
| 304 | A | `esp32/components/ui/fonts/font_icon_32.c` |
| 305 | D | `esp32/components/ui/fonts/ui_font_iconfont128.c` |
| 306 | D | `esp32/components/ui/fonts/ui_font_iconfont32.c` |
| 307 | D | `esp32/components/ui/fonts/ui_font_iconfont36.c` |
| 308 | D | `esp32/components/ui/fonts/ui_font_iconfont48.c` |
| 309 | D | `esp32/components/ui/fonts/ui_font_iconfont96.c` |
| 310 | M | `esp32/components/ui/fonts/ui_fonts.c` |
| 311 | M | `esp32/components/ui/fonts/ui_fonts.h` |
| 312 | M | `esp32/components/ui/fonts/ui_icons.h` |
| 313 | M | `esp32/components/ui/i18n/gen_i18n.py` |
| 314 | D | `esp32/components/ui/i18n/lv_i18n.c` |
| 315 | D | `esp32/components/ui/i18n/lv_i18n.h` |
| 316 | M | `esp32/components/ui/i18n/strings.csv` |
| 317 | A | `esp32/components/ui/images/img_wallpaper_1.c` |
| 318 | A | `esp32/components/ui/images/img_wallpaper_2.c` |
| 319 | A | `esp32/components/ui/images/img_wallpaper_3.c` |
| 320 | A | `esp32/components/ui/images/ui_images.h` |
| 321 | D | `esp32/components/ui/pages/gif/ui_page_gif.c` |
| 322 | D | `esp32/components/ui/pages/gif/ui_page_gif.h` |
| 323 | D | `esp32/components/ui/pages/home/ui_page_home.c` |
| 324 | D | `esp32/components/ui/pages/home/ui_page_home.h` |
| 325 | D | `esp32/components/ui/pages/home/ui_page_home_panel.c` |
| 326 | D | `esp32/components/ui/pages/home/ui_page_home_panel.h` |
| 327 | D | `esp32/components/ui/pages/menu/ui_menu_host.c` |
| 328 | D | `esp32/components/ui/pages/menu/ui_menu_host.h` |
| 329 | D | `esp32/components/ui/pages/menu/ui_menu_model.c` |
| 330 | D | `esp32/components/ui/pages/menu/ui_menu_model.h` |
| 331 | D | `esp32/components/ui/pages/menu/ui_menu_root.c` |
| 332 | D | `esp32/components/ui/pages/menu/ui_menu_root.h` |
| 333 | D | `esp32/components/ui/pages/menu/views/ui_menu_transfer.c` |
| 334 | D | `esp32/components/ui/pages/menu/views/ui_menu_views.c` |
| 335 | D | `esp32/components/ui/pages/menu/views/ui_menu_views.h` |
| 336 | D | `esp32/components/ui/pages/menu/views/ui_transfer_state.h` |
| 337 | D | `esp32/components/ui/pages/settings/ui_page_settings.c` |
| 338 | D | `esp32/components/ui/pages/settings/ui_page_settings.h` |
| 339 | D | `esp32/components/ui/pages/system/ui_page_charge.c` |
| 340 | D | `esp32/components/ui/pages/system/ui_page_charge.h` |
| 341 | D | `esp32/components/ui/pages/system/ui_page_shutdown.c` |
| 342 | D | `esp32/components/ui/pages/system/ui_page_shutdown.h` |
| 343 | D | `esp32/components/ui/pages/system/ui_page_startup.c` |
| 344 | D | `esp32/components/ui/pages/system/ui_page_startup.h` |
| 345 | A | `esp32/components/ui/pages/ui_global_settings_bridge.c` |
| 346 | A | `esp32/components/ui/pages/ui_global_settings_bridge.h` |
| 347 | A | `esp32/components/ui/pages/ui_global_settings_sheet.c` |
| 348 | A | `esp32/components/ui/pages/ui_global_settings_sheet.h` |
| 349 | A | `esp32/components/ui/pages/ui_page_launcher.c` |
| 350 | A | `esp32/components/ui/pages/ui_page_launcher.h` |
| 351 | A | `esp32/components/ui/pages/ui_page_startup.c` |
| 352 | A | `esp32/components/ui/pages/ui_page_startup.h` |
| 353 | A | `esp32/components/ui/pages/ui_settings_panel.c` |
| 354 | A | `esp32/components/ui/pages/ui_settings_panel.h` |
| 355 | A | `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c` |
| 356 | A | `esp32/components/ui/pages/ui_wallpaper_rebind_modal.h` |
| 357 | M | `esp32/components/ui/ui.c` |
| 358 | D | `esp32/components/ui/ui_input.c` |
| 359 | D | `esp32/components/ui/ui_input.h` |
| 360 | A | `esp32/components/wallpaper_animation/CMakeLists.txt` |
| 361 | A | `esp32/components/wallpaper_animation/include/eebadge/wallpaper_animation.h` |
| 362 | A | `esp32/components/wallpaper_animation/include/eebadge/wallpaper_animation_player.h` |
| 363 | A | `esp32/components/wallpaper_animation/wallpaper_animation.c` |
| 364 | A | `esp32/components/wallpaper_animation/wallpaper_animation_player.c` |
| 365 | A | `esp32/components/wallpaper_animation/wallpaper_animation_player_core.c` |
| 366 | A | `esp32/components/wallpaper_animation/wallpaper_animation_player_core.h` |
| 367 | D | `esp32/dependencies.lock` |
| 368 | A | `esp32/environment.lock.json` |
| 369 | M | `esp32/main/CMakeLists.txt` |
| 370 | M | `esp32/main/main.c` |
| 371 | M | `esp32/partitions/partitions_16mb.csv` |
| 372 | M | `esp32/partitions/partitions_32mb.csv` |
| 373 | A | `esp32/partitions/partitions_32mb_v2.csv` |
| 374 | A | `esp32/partitions/partitions_4mb.csv` |
| 375 | A | `esp32/porting/README.md` |
| 376 | A | `esp32/porting/source-lock.json` |
| 377 | A | `esp32/porting/source-map.json` |
| 378 | M | `esp32/sdkconfig.defaults` |
| 379 | A | `esp32/sdkconfig.defaults.eebadge_s3` |
| 380 | A | `esp32/sdkconfig.defaults.eebadge_v1` |
| 381 | M | `esp32/sdkconfig.defaults.esp32s3` |
| 382 | A | `esp32/tests/architecture/architecture-gate.psm1` |
| 383 | A | `esp32/tests/architecture/branch-policy.test.ps1` |
| 384 | A | `esp32/tests/architecture/codex-pomodoro-ui.test.ps1` |
| 385 | A | `esp32/tests/architecture/component-layering.test.ps1` |
| 386 | A | `esp32/tests/architecture/display-performance.test.ps1` |
| 387 | A | `esp32/tests/architecture/home-navigation-contract.test.ps1` |
| 388 | A | `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1` |
| 389 | A | `esp32/tests/architecture/lvgl-ownership.test.ps1` |
| 390 | A | `esp32/tests/architecture/nvs-ownership.test.ps1` |
| 391 | A | `esp32/tests/architecture/project-structure.test.ps1` |
| 392 | A | `esp32/tests/architecture/random-provider-dependency.test.ps1` |
| 393 | A | `esp32/tests/architecture/simulator-interaction-parity.test.ps1` |
| 394 | A | `esp32/tests/architecture/wallpaper-animation-performance.test.ps1` |
| 395 | A | `esp32/tests/architecture/wallpaper-ble-layering.test.ps1` |
| 396 | A | `esp32/tests/architecture/wallpaper-ble-review.test.ps1` |
| 397 | A | `esp32/tests/architecture/wallpaper-capacity-worker.test.ps1` |
| 398 | A | `esp32/tests/architecture/wallpaper-rebind-contract.test.ps1` |
| 399 | A | `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1` |
| 400 | A | `esp32/tests/architecture/wallpaper-v2-gatt.test.ps1` |
| 401 | A | `esp32/tests/architecture/wallpaper-value-contract.test.ps1` |
| 402 | A | `esp32/tests/architecture/weather-ui-contract.test.ps1` |
| 403 | A | `esp32/tests/bsp/bsp-contract.test.ps1` |
| 404 | A | `esp32/tests/bsp/cst9217-report-ack.test.ps1` |
| 405 | A | `esp32/tests/bsp/display-performance.test.ps1` |
| 406 | A | `esp32/tests/bsp/eebadge-175c-reset-pins.test.ps1` |
| 407 | A | `esp32/tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin` |
| 408 | A | `esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin` |
| 409 | A | `esp32/tests/fixtures/wallpaper-animation/transfer-v2-golden.json` |
| 410 | A | `esp32/tests/host/CMakeLists.txt` |
| 411 | A | `esp32/tests/host/app-events-host.test.ps1` |
| 412 | A | `esp32/tests/host/app_bridge_test.c` |
| 413 | A | `esp32/tests/host/app_interaction_bindings_test.c` |
| 414 | A | `esp32/tests/host/business-runtime-contract.test.ps1` |
| 415 | A | `esp32/tests/host/display_disc_mask_test.c` |
| 416 | A | `esp32/tests/host/domain_models_test.c` |
| 417 | A | `esp32/tests/host/eepa_conformance_test.py` |
| 418 | A | `esp32/tests/host/fakes/fake_ble_runtime.c` |
| 419 | A | `esp32/tests/host/fakes/fake_lvgl.c` |
| 420 | A | `esp32/tests/host/fakes/fake_runtime.c` |
| 421 | A | `esp32/tests/host/fakes/fake_ui_settings_services.c` |
| 422 | A | `esp32/tests/host/fakes/fake_wallpaper_storage.c` |
| 423 | A | `esp32/tests/host/fakes/fake_wallpaper_storage.h` |
| 424 | A | `esp32/tests/host/fakes/include/esp_err.h` |
| 425 | A | `esp32/tests/host/fakes/include/esp_event.h` |
| 426 | A | `esp32/tests/host/fakes/include/esp_heap_caps.h` |
| 427 | A | `esp32/tests/host/fakes/include/esp_log.h` |
| 428 | A | `esp32/tests/host/fakes/include/esp_partition.h` |
| 429 | A | `esp32/tests/host/fakes/include/esp_spiffs.h` |
| 430 | A | `esp32/tests/host/fakes/include/esp_timer.h` |
| 431 | A | `esp32/tests/host/fakes/include/fake_ble_runtime.h` |
| 432 | A | `esp32/tests/host/fakes/include/fake_runtime.h` |
| 433 | A | `esp32/tests/host/fakes/include/freertos/FreeRTOS.h` |
| 434 | A | `esp32/tests/host/fakes/include/freertos/queue.h` |
| 435 | A | `esp32/tests/host/fakes/include/freertos/semphr.h` |
| 436 | A | `esp32/tests/host/fakes/include/freertos/task.h` |
| 437 | A | `esp32/tests/host/fakes/include/host/ble_att.h` |
| 438 | A | `esp32/tests/host/fakes/include/host/ble_gap.h` |
| 439 | A | `esp32/tests/host/fakes/include/host/ble_gatt.h` |
| 440 | A | `esp32/tests/host/fakes/include/host/ble_hs.h` |
| 441 | A | `esp32/tests/host/fakes/include/host/ble_hs_mbuf.h` |
| 442 | A | `esp32/tests/host/fakes/include/host/ble_sm.h` |
| 443 | A | `esp32/tests/host/fakes/include/host/ble_store.h` |
| 444 | A | `esp32/tests/host/fakes/include/lvgl.h` |
| 445 | A | `esp32/tests/host/fakes/include/nimble/nimble_port.h` |
| 446 | A | `esp32/tests/host/fakes/include/nimble/nimble_port_freertos.h` |
| 447 | A | `esp32/tests/host/fakes/include/os/os_mbuf.h` |
| 448 | A | `esp32/tests/host/fakes/include/services/gap/ble_svc_gap.h` |
| 449 | A | `esp32/tests/host/gesture_arena_test.c` |
| 450 | A | `esp32/tests/host/global_settings_sheet_test.c` |
| 451 | A | `esp32/tests/host/home_navigation_test.c` |
| 452 | A | `esp32/tests/host/lvgl_timer_ownership_test.c` |
| 453 | A | `esp32/tests/host/page_manager_test.c` |
| 454 | A | `esp32/tests/host/pomodoro_view_test.c` |
| 455 | A | `esp32/tests/host/spiffs_mount_test.c` |
| 456 | A | `esp32/tests/host/spiffs_reclaim_test.c` |
| 457 | A | `esp32/tests/host/storage_adapter_test.c` |
| 458 | A | `esp32/tests/host/task_runtime_command_router_test.c` |
| 459 | A | `esp32/tests/host/wallpaper_animation_core_test.c` |
| 460 | A | `esp32/tests/host/wallpaper_animation_package_test.c` |
| 461 | A | `esp32/tests/host/wallpaper_animation_player_test.c` |
| 462 | A | `esp32/tests/host/wallpaper_ble_disconnect_recovery_test.c` |
| 463 | A | `esp32/tests/host/wallpaper_ble_fence_test.c` |
| 464 | A | `esp32/tests/host/wallpaper_ble_notify_guard_test.c` |
| 465 | A | `esp32/tests/host/wallpaper_ble_transport_readiness_test.c` |
| 466 | A | `esp32/tests/host/wallpaper_ble_transport_test.c` |
| 467 | A | `esp32/tests/host/wallpaper_catalog_task_test.c` |
| 468 | A | `esp32/tests/host/wallpaper_io_auth_loss_test.c` |
| 469 | A | `esp32/tests/host/wallpaper_io_radio_start_test.c` |
| 470 | A | `esp32/tests/host/wallpaper_io_reset_guard_test.c` |
| 471 | A | `esp32/tests/host/wallpaper_io_shutdown_guard_test.c` |
| 472 | A | `esp32/tests/host/wallpaper_io_worker_projection_test.c` |
| 473 | A | `esp32/tests/host/wallpaper_navigation_session_closer_test.c` |
| 474 | A | `esp32/tests/host/wallpaper_owner_test.c` |
| 475 | A | `esp32/tests/host/wallpaper_projection_normalizer_test.c` |
| 476 | A | `esp32/tests/host/wallpaper_protocol_test.c` |
| 477 | A | `esp32/tests/host/wallpaper_rebind_journal_test.c` |
| 478 | A | `esp32/tests/host/wallpaper_rebind_modal_test.c` |
| 479 | A | `esp32/tests/host/wallpaper_rebind_protocol_test.c` |
| 480 | A | `esp32/tests/host/wallpaper_rebind_service_test.c` |
| 481 | A | `esp32/tests/host/wallpaper_rebind_session_test.c` |
| 482 | A | `esp32/tests/host/wallpaper_rebind_worker_test.c` |
| 483 | A | `esp32/tests/host/wallpaper_repository_test.c` |
| 484 | A | `esp32/tests/host/wallpaper_runtime_test.c` |
| 485 | A | `esp32/tests/host/wallpaper_surface_test.c` |
| 486 | A | `esp32/tests/host/wallpaper_transfer_service_test.c` |
| 487 | A | `esp32/tests/host/wallpaper_view_footer_test.c` |
| 488 | A | `esp32/tests/porting/i18n-generator.test.ps1` |
| 489 | A | `esp32/tests/porting/source-integrity.test.ps1` |
| 490 | A | `esp32/tests/porting/ui-assets.test.ps1` |
| 491 | A | `esp32/tests/porting/wallpaper-animation-conformance.test.ps1` |
| 492 | A | `esp32/tests/run-tests.ps1` |
| 493 | A | `esp32/tests/workflow/build-contract.test.ps1` |
| 494 | A | `esp32/tests/workflow/device-safety.test.ps1` |
| 495 | A | `esp32/tests/workflow/environment-contract.test.ps1` |
| 496 | A | `esp32/tests/workflow/navigation-trace-parser.test.ps1` |
| 497 | A | `esp32/tests/workflow/profile-validation.test.ps1` |
| 498 | D | `esp32/tools/BLE_TESTING.md` |
| 499 | D | `esp32/tools/README` |
| 500 | A | `esp32/tools/README.md` |
| 501 | D | `esp32/tools/assets_push.py` |
| 502 | D | `esp32/tools/bank_from_file.py` |
| 503 | D | `esp32/tools/ble_ota_proto.py` |
| 504 | D | `esp32/tools/ble_transfer_test.py` |
| 505 | D | `esp32/tools/ble_update.py` |
| 506 | A | `esp32/tools/bootstrap.ps1` |
| 507 | A | `esp32/tools/build.ps1` |
| 508 | A | `esp32/tools/common.ps1` |
| 509 | A | `esp32/tools/convert_wallpaper.py` |
| 510 | A | `esp32/tools/debug.ps1` |
| 511 | A | `esp32/tools/doctor.ps1` |
| 512 | D | `esp32/tools/eegf.py` |
| 513 | A | `esp32/tools/flash.ps1` |
| 514 | D | `esp32/tools/flash_assets.py` |
| 515 | D | `esp32/tools/flash_gif_banks.py` |
| 516 | A | `esp32/tools/fonts/README.md` |
| 517 | A | `esp32/tools/fonts/verify-fonts.ps1` |
| 518 | D | `esp32/tools/generate_ui_fonts.ps1` |
| 519 | D | `esp32/tools/gif_info.py` |
| 520 | D | `esp32/tools/gif_to_bank_compressed.py` |
| 521 | D | `esp32/tools/gif_to_frames.py` |
| 522 | A | `esp32/tools/import-source.ps1` |
| 523 | A | `esp32/tools/monitor.ps1` |
| 524 | D | `esp32/tools/ota_push.py` |
| 525 | D | `esp32/tools/pack_assets.py` |
| 526 | A | `esp32/tools/parse_navigation_trace.py` |
| 527 | D | `esp32/tools/test_ble_workflow.py` |
| 528 | D | `esp32/tools/ui_tests/CMakeLists.txt` |
| 529 | D | `esp32/tools/ui_tests/README.md` |
| 530 | D | `esp32/tools/ui_tests/home_service_stubs.c` |
| 531 | D | `esp32/tools/ui_tests/lv_conf.h` |
| 532 | D | `esp32/tools/ui_tests/render_transfer_previews.ps1` |
| 533 | D | `esp32/tools/ui_tests/run.cmd` |
| 534 | D | `esp32/tools/ui_tests/shims/app_bridge.h` |
| 535 | D | `esp32/tools/ui_tests/shims/esp_err.h` |
| 536 | D | `esp32/tools/ui_tests/shims/esp_heap_caps.h` |
| 537 | D | `esp32/tools/ui_tests/shims/esp_log.h` |
| 538 | D | `esp32/tools/ui_tests/shims/esp_partition.h` |
| 539 | D | `esp32/tools/ui_tests/shims/esp_timer.h` |
| 540 | D | `esp32/tools/ui_tests/test_asset_picker.c` |
| 541 | D | `esp32/tools/ui_tests/test_assets_service.c` |
| 542 | D | `esp32/tools/ui_tests/test_ble_stop.c` |
| 543 | D | `esp32/tools/ui_tests/test_settings.c` |
| 544 | D | `esp32/tools/ui_tests/test_system_pages.c` |
| 545 | D | `esp32/tools/ui_tests/test_ui.c` |
| 546 | A | `esp32/tools/wallpaper-animation/README.md` |
| 547 | A | `esp32/tools/wallpaper-animation/ble_upload.ps1` |
| 548 | A | `esp32/tools/wallpaper-animation/eepa_conformance.py` |

## 8. 验证证据与实机范围

- 当前 `Suite all`：10 组通过、0 失败。覆盖 main 真实 LVGL/服务、原有业务/typed event、EEGF parser、共享 fixtures、profile/OTA wrapper。旧架构全选保留为 `legacy`，合并前 35/35 不是本轮结果。
- V1/S3 均从 clean 目录开始构建，修复字体配置与无 PMIC 接口后，最终 wrapper build 均 exit 0。V1 签名镜像 1,970,176 bytes，2 MiB 槽剩 126,976 bytes（124 KiB）；S3 1,904,640 bytes，4 MiB 槽剩 2,289,664 bytes。
- 真实 project_description/compile_commands 检查：main asset_store/gif_player/ble_ota 存在，旧 SPIFFS/eebadge_storage/wallpaper_animation、旧 runtime/worker/Launcher/UI apps 不在编译闭包。
- 两端共享 15 文件逐字节一致；5 个 main 编码器重建 oracle、5 个生产 C parser 正例通过，固定文件包括 EENV/控制帧/466×466 素材。Git 属性保留原字节，已比对索引/APP提交。
- 上位机 `07175895f125c62c1d81599887940d7c34597445`：676 Flutter tests passed、6 skipped、31 JVM tests passed、analyze 无问题、验收 APK 构建和审计通过。
- 独立审查所发现问题已修复；无未解决 Git 冲突。
- 本轮未操作设备：未擦除、烧录、安装 APK 或实传 BLE。显示、触控、传输/播放、删除和重启恢复仍需实机验收。

详细验证记录见 [集成报告](../reports/2026-09-06-main-ui-animation-integration.md)。

## 9. 上位机协调结果

指定任务 `01a0729d-4e1e-7650-a511-bddaff0e59ce` 已完成实际整改并提交至 `codex/main-eegf-assets`，工作树 `C:/Users/landin/.codex/worktrees/main-eegf-app/EEBadge-APP`。原 `main/c815566` 工作区和旧 raw-v2 工作树均未改写。

采用 main EEGF zlib 静态/视频动画、EENV、5377 BLE 服务、START target=1、逐块 CRC/ACK；FINISH 结果不确定时不 ABORT/自动重传，界面提示可能已保存并隐藏重试。按实际 GATT 区分 main 与旧 v1，main 不触发 OS 配对。MJPEG 只保留共享格式样本，APP 暂未开放上传；视频当前最多 12 帧，5/8/10 fps 分别对应最长 2.4/1.5/1.2 秒，这是 APP 本地资源限制。

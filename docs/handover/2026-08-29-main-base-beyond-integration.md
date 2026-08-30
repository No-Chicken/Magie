# EEBadge FW main-base beyond 集成交接（2026-08-29）

> Historical, non-normative integration snapshot. It records the repository
> state and verification facts as of 2026-08-29. Current animation work is
> superseded by `docs/protocols/wallpaper-animation-package-v2.md` and the
> animation clauses in `docs/protocols/wallpaper-transfer-v2.md`; current
> tooling and tests must not route through this handoff.

## 1. 仓库与分支

- 仓库：`git@github.com:No-Chicken/EEBadge.git`
- 工作分支：`codex/integrate-main-dev-hybrid`
- 本分支集成前提交：`697d588d81effb51322dce8117e7bd7f64799486`
- 本次吸收的 `origin/main`：`8137385162698cc261f4cb12bd58c2bb821caca8`
- 目标形态：以当前 `main` 为共同基线，保留本分支已经完成的 Wallpaper/Launcher 增强，形成可继续开发的 beyond 分支。

本文所在提交是一个普通 merge commit；未执行 rebase、历史改写或 force-push。

## 2. 本次集成结果

### 保留的分支能力

- Wallpaper/Launcher 单一所有权导航与页面生命周期。
- EEPA 动画播放器的密集帧快速路径、持久 reader、双 record 异步预取、绝对 deadline 和超时重锚。
- Wallpaper BLE v2 的容量保护、幂等提交、历史去重、失败回滚和 fail-closed 行为。
- 既有 Wallpaper 测试门禁、实机安全约束和存储兼容性。

### 吸收的 main 能力

- 事件桥从 `app_events` 统一迁移为 `app_bridge`。
- BSP 显示实现拆分为 `bsp_display.c`，并接入按键、I2C、IMU、PMIC、RTC、音频和自检能力。
- 新增 PCF8563 RTC 组件，以及 power/settings/time service 更新。
- App runtime 接入按键、IMU、PMIC 任务；UI、主入口、构建依赖和默认配置同步到 main 的硬件平台结构。

### 冲突整合原则

- Wallpaper 导航、播放和 BLE 数据语义以本分支已验证实现为准。
- 公共命名、硬件驱动和外设服务以 main 的 `app_bridge`/BSP 结构为准。
- App 可以依赖 BSP 对外公开的硬件能力，但不得直接依赖板级 pin 或 BSP 私有实现。
- UI/LVGL 继续保持单一所有权，硬件扩展不得绕过现有 command/state/navigation 边界。
- 生成脚本兼容仓库锁定的 Python 版本；Host 测试补齐 Windows CRT、storage include 和 FreeRTOS fake 定义。

## 3. 主要文件范围

- `esp32/components/app_bridge/`：事件桥重命名和接口适配。
- `esp32/components/bsp_eebadge/`：显示拆分以及 button/I2C/IMU/PMIC/RTC/audio 接入。
- `esp32/components/pcf8563/`：RTC 驱动。
- `esp32/components/svc/`：power/settings/time service。
- `esp32/components/app/`、`esp32/components/ui/`、`esp32/main/`：运行时、UI 和启动装配。
- `esp32/tests/`：架构、BSP、Host 和 Wallpaper 兼容性门禁。
- `docs/architecture/firmware-architecture.md`、`esp32/README.md`：架构命名和依赖边界同步。

## 4. 验证状态

### 已完成

- `git diff --check`：通过。
- PowerShell 全套测试：34 项中 27 项通过。
- Wallpaper 动画性能、BLE 分层、v2 GATT、容量 worker、rebind、value contract、单一所有权等核心门禁通过。
- BSP contract、display performance、CST9217 ack、项目结构、构建/设备/环境 contract、i18n generator 等门禁通过。

### 因本机外部环境未完成的 7 项

这些项目不是断言失败，均在准备外部依赖或 Host 构建工具阶段停止：

1. `component-layering`：创建外部 CMake reparse point 需要管理员权限。
2. `simulator-interaction-parity`：缺少锁定的 simulator reference `b8af97ed...`。
3. `wallpaper-single-owner-navigation`：其真实 trace producer/parser 依赖 Host CMake 工具链。
4. `app-events-host`：当前普通 PowerShell PATH 没有 `cmake`。
5. `source-integrity`：缺少外部 `eepakiFirmware` 源仓；需设置 `EEBADGE_EEPAKI_SOURCE_ROOT`。
6. `navigation-trace-parser`：缺少可用的 Host CMake generator。
7. `profile-validation`：普通 PowerShell PATH 没有 `cmake.exe`。

进入 ESP-IDF 环境后可以找到 CMake，但现有 Host 脚本固定使用 `MinGW Makefiles`，本机未安装 MinGW，因此这些 Host 项仍不能在本机闭环。后续建议让脚本支持 Ninja，或在 CI/开发机补齐 MinGW。

### ESP-IDF 真实构建

- 目标板：`eebadge_v1`
- ESP-IDF：5.5.4 锁定环境
- 状态：全量构建通过。
- App：4,371,840 B；8 MiB app 分区剩余 4,016,768 B（约 48%）。
- App SHA-256：`14d2a7aa70b710be19147f2e75e822d7473779527787970ae65dc1302bb0b646`
- ELF SHA-256：`07efd9233a4e80ae1bcf80955a2de3ceb47c6a31f8bbaaccbfa2b3ba8f9109d0`
- Bootloader SHA-256：`aa2ea4d703a20cdef628956ec94ed6efcec9e363ab21317c305181de528c9422`
- Partition table SHA-256：`d3e6663d9cbd407623c82f215df58a5c9bd1e353fd937ad519018c06fd9298fb`
- Windows 构建兼容参数：禁用 ccache，并将 `CPLUS_INCLUDE_PATH` 指向 ESP32-S3 toolchain 的 `xtensa-esp-elf/esp32s3/no-rtti` 目录，以避开长路径/标准库头文件解析问题。

构建期间发现 main 引入的 RTC 代码使用了 ESP-IDF/newlib 未声明的 `timegm()`。本次已改成 PCF8563 支持年份范围内的确定性 UTC→epoch 换算，不修改全局 `TZ`，修复后完整链接成功。

## 5. 安全与持久化说明

- 本次只进行源码合并、测试、构建、提交和推送。
- 未烧录设备，未擦除 flash。
- 未修改 NVS、storage、SPIFFS，也未执行 GC、素材上传或删除。
- 构建产物、串口日志、诊断缓存和素材二进制不进入提交。

## 6. 后续建议

1. 在具备 MinGW 或已适配 Ninja 的 Windows/CI 环境重跑 7 个 Host/外部依赖项目。
2. 提供 simulator reference 和 `EEBADGE_EEPAKI_SOURCE_ROOT` 后补齐 parity/source-integrity 验证。
3. 对 `eebadge_s3` 再做一次完整构建，确认新增 BSP 外设在两个 board profile 下均闭环。
4. 实机验证时沿用三段无擦除流程，只写 bootloader、partition table 和 factory app，不触碰 NVS/storage。
5. 后续 OTA 设计应基于本次 main-base beyond 分支继续，避免从旧 `app_events` 或旧单体 BSP 结构分叉。

## 7. 接手检查清单

```powershell
git switch codex/integrate-main-dev-hybrid
git pull --ff-only origin codex/integrate-main-dev-hybrid
git status --short --branch
git log -1 --oneline --decorate
```

进入 `esp32` 后运行仓库测试：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/run-tests.ps1 -Suite all
```

任何当前的后续合并或发布前，应以
`docs/protocols/wallpaper-animation-package-v2.md` 和
`docs/protocols/wallpaper-transfer-v2.md` 的冻结契约为准，确认 Wallpaper
单一所有权、raw EEPA v2、BLE v2 wire contract 和 NVS/storage 安全边界没有被改变。
本文正文中关于 EEPA v1 的描述仅记录 2026-08-29 当时状态，不再构成当前验收要求。

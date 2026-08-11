# EEBadge 固件严格分层迁移实施计划

> **执行要求：** 按任务顺序逐项执行。每项先建立会失败的测试或门禁，再实现最小
> 变更使其通过；每项独立验证、独立本地提交。任何时候都不得 push。

**目标：** 将 EEPaki 已验证的 Launcher、Wallpaper、Weather、Codex Usage 和
Pomodoro 功能迁入 EEBadge 原生 ESP-IDF 架构，并完成构建、COM3 烧录和实机验收
准备。

**架构：** 保持 `main / bsp_eebadge / app_events / app / ui` 五个职责边界。
`app` 和 `ui` 只能通过 `app_events` 通信；业务层不感知 LVGL 或板级细节；动画只
消费 UI 渲染状态。目标工程直接基于 EEBadge Git 历史，EEPaki 和 `simulator/`
只作为锁定来源。

**技术栈：** ESP-IDF 5.5.4、FreeRTOS、LVGL 9.x、Espressif
`esp_lvgl_adapter`、CO5300、CST9217、PowerShell 测试与工作流、CMake 主机测试。

**源基线：**

- EEBadge：`6e2ea1a3dabcdaa7b24280ebcc3853bec5bd6569`
- EEPaki 固件：`2e0e6af7a3f4e065b4a0da4cb6090fe983ff0ca2`
- Simulator 导入基线：
  `4da46e65c1e55afdcc7ccfd08a800ce75f25f70f`

---

## Task 1：建立架构门禁

**新增文件：**

- `esp32/tests/run-tests.ps1`
- `esp32/tests/architecture/component-layering.test.ps1`
- `esp32/tests/architecture/project-structure.test.ps1`
- `esp32/tests/architecture/lvgl-ownership.test.ps1`
- `esp32/tests/architecture/branch-policy.test.ps1`

**检查文件：**

- `esp32/main/CMakeLists.txt`
- `esp32/components/app/CMakeLists.txt`
- `esp32/components/ui/CMakeLists.txt`
- `esp32/components/app_events/CMakeLists.txt`
- `esp32/components/bsp_eebadge/CMakeLists.txt`

### 1.1 写失败测试

门禁必须验证：

- `app` 中出现 `lvgl.h`、`bsp_eebadge.h`、`components/ui` 或 UI target 时失败。
- `ui` 中出现 `components/app`、Provider、Domain 私有头文件或 app target 时失败。
- `app_events` 中出现 LVGL、BSP、app、ui 依赖时失败。
- `bsp_eebadge` 中出现 app 或 ui 依赖时失败。
- `main` 除四个允许组件外出现业务源文件时失败。
- 设备代码出现 `lv_timer_handler()` 时失败。
- 分支名出现 `codex`、`agent` 或 `agents` 时失败。
- 对临时 fixture 故意注入上述违规内容时，门禁能够拒绝。

运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\esp32\tests\run-tests.ps1 `
  -Suite architecture
```

预期：初次因缺少目标结构或 fixture 断言而失败。

### 1.2 实现门禁

使用 PowerShell 解析 CMake `REQUIRES/PRIV_REQUIRES` 和 C/C++ `#include`。禁止用
只匹配单行的脆弱正则；必须覆盖多行 CMake 调用，并包含 adversarial fixture。

### 1.3 验证与提交

预期输出：

```text
EEBADGE_ARCHITECTURE_OK violations=0 adversarial=1
```

本地提交：

```text
test: enforce EEBadge firmware layers
```

---

## Task 2：建立项目独立环境与受控工作流

**新增文件：**

- `esp32/environment.lock.json`
- `esp32/tools/common.ps1`
- `esp32/tools/bootstrap.ps1`
- `esp32/tools/doctor.ps1`
- `esp32/tools/build.ps1`
- `esp32/tools/flash.ps1`
- `esp32/tools/monitor.ps1`
- `esp32/tools/debug.ps1`
- `esp32/tools/README.md`
- `esp32/tests/workflow/environment-contract.test.ps1`
- `esp32/tests/workflow/build-contract.test.ps1`
- `esp32/tests/workflow/device-safety.test.ps1`

**修改文件：**

- `esp32/.gitignore`
- `esp32/tests/run-tests.ps1`
- `esp32/README.md`

**参考但不直接复制：**

- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\scripts\common.ps1`
- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\scripts\bootstrap.ps1`
- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\scripts\build-eepaki.ps1`
- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\scripts\flash-eepaki.ps1`

### 2.1 写失败测试

验证环境只能落在：

```text
esp32/.toolchain/
esp32/.cache/
esp32/build/
esp32/artifacts/
```

锁定 ESP-IDF `v5.5.4` 和目标 `esp32s3`。烧录必须消费构建生成的内容寻址 manifest，
不得隐式重建，不得接受路径、大小或 SHA-256 已变化的镜像。

### 2.2 实现最小工作流

- `bootstrap.ps1` 准备项目内 ESP-IDF/Python/工具。
- `doctor.ps1` 核对锁、工具、依赖、COM 设备和目标芯片。
- `build.ps1` 使用 `idf.py -B build` clean build，并原子写 manifest。
- `flash.ps1` 校验 manifest 后调用项目内 esptool。
- `monitor.ps1` 和 `debug.ps1` 复用同一验证边界。

### 2.3 验证与提交

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\esp32\tests\run-tests.ps1 `
  -Suite workflow
powershell -NoProfile -ExecutionPolicy Bypass -File .\esp32\tools\bootstrap.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\esp32\tools\doctor.ps1
```

本地提交：

```text
build: add isolated EEBadge firmware workflow
```

---

## Task 3：固定迁移来源和文件映射

**新增文件：**

- `esp32/porting/source-lock.json`
- `esp32/porting/source-map.json`
- `esp32/porting/README.md`
- `esp32/tools/import-source.ps1`
- `esp32/tests/porting/source-integrity.test.ps1`

### 3.1 写失败测试

测试必须拒绝：

- EEPaki 或 Simulator 提交发生漂移。
- 映射路径包含 `..`、反斜杠、重解析点或工作区外目标。
- 已迁移的 unchanged 文件哈希变化。
- 直接把 `simulator/` 加入 include path 或 CMake component。

### 3.2 建立映射

按职责映射到 `app`、`ui` 或测试支持文件。导入工具只读取锁定 Git blob，不能读取
来源工作树，也不能覆盖已存在目标文件。

### 3.3 验证与提交

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\esp32\tools\import-source.ps1 `
  -VerifyOnly
```

本地提交：

```text
chore: lock EEPaki migration sources
```

---

## Task 4：验证并完善 BSP

**修改文件：**

- `esp32/components/bsp_eebadge/bsp_eebadge.c`
- `esp32/components/bsp_eebadge/include/bsp_eebadge.h`
- `esp32/components/bsp_eebadge/CMakeLists.txt`
- `esp32/components/bsp_eebadge/Kconfig`
- `esp32/components/bsp_eebadge/boards/eebadge_s3/board.h`
- `esp32/sdkconfig.defaults`
- `esp32/sdkconfig.defaults.esp32s3`

**新增文件：**

- `esp32/tests/bsp/bsp-contract.test.ps1`
- `esp32/tests/bsp/display-performance.test.ps1`

### 4.1 写失败测试

验证：

- Brightness/rotation API 不得错误地受 `HAS_TOUCH` 条件编译包围。
- 引脚和几何只存在于 `boards/<board>/board.h`。
- CO5300 gap、初始化序列和 2 像素刷新对齐保持。
- PSRAM 双缓冲、buffer height、刷新周期和传输队列存在明确配置。
- UI/App 中不存在 GPIO、CO5300 或 CST9217 型号引用。

### 4.2 实现

先让 EEBadge 原始基线在目标工具链 clean build。随后只把已测量有效的刷新参数从
EEPaki 迁入 BSP，不引入 Waveshare 整体 BSP。

### 4.3 设备验证与提交

```powershell
.\esp32\tools\build.ps1 -Clean
.\esp32\tools\flash.ps1 -Port COM3
.\esp32\tools\monitor.ps1 -Port COM3
```

确认显示、触摸、亮度和无重启后提交：

```text
fix: harden EEBadge board support
```

---

## Task 5：扩展类型化 `app_events`

**修改文件：**

- `esp32/components/app_events/include/app_events.h`
- `esp32/components/app_events/app_events.c`
- `esp32/components/app_events/CMakeLists.txt`

**新增文件：**

- `esp32/components/app_events/include/eebadge/events/app_event_ids.h`
- `esp32/components/app_events/include/eebadge/events/ui_state.h`
- `esp32/components/app_events/include/eebadge/events/ui_command.h`
- `esp32/tests/host/app_events_test.c`
- `esp32/tests/host/CMakeLists.txt`

### 5.1 写失败测试

覆盖：

- 高频状态队列 FIFO 和队列满策略。
- 各消息的版本、大小和 App 类型。
- 消息中不存在动态所有权裸指针。
- UI command 可通过事件总线到达业务 handler。
- 初始化幂等，销毁测试环境后可再次初始化。

### 5.2 实现

`app_ui_msg_t` 改为带 `version/type/sequence/timestamp` 的类型化值对象。各 App 的
payload 使用定长 union 或独立结构。保留 `app_ui_post/receive` 和
`app_event_post/register` 作为稳定 API。

### 5.3 验证与提交

本地提交：

```text
feat: add typed app and UI event contracts
```

---

## Task 6：迁移纯业务 Domain 和 Demo Provider

**新增目录：**

- `esp32/components/app/domain/weather/`
- `esp32/components/app/domain/pomodoro/`
- `esp32/components/app/domain/codex_usage/`
- `esp32/components/app/domain/wallpaper/`
- `esp32/components/app/providers/demo/weather/`
- `esp32/components/app/providers/demo/codex_usage/`

**修改文件：**

- `esp32/components/app/CMakeLists.txt`
- `esp32/components/app/app.c`

**来源：**

- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\software\EEPaki\User\Domain\`
- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\software\EEPaki\User\Providers\demo\`

### 6.1 写失败主机测试

移植并适配：

- Weather 八场景数据、自动轮转和手动 next/previous。
- Pomodoro 时间设置、启动、暂停、恢复、重置。
- Codex Usage 缓存、格式化和 Demo 场景。
- Wallpaper 状态选择。

Domain 测试编译时不链接 LVGL 或 BSP。先确认测试因目标实现缺失失败。

### 6.2 实现

迁移纯 C 状态机和 Provider 接口。删除所有 UI include 和回调；状态变化通过 Task
组装后进入 `app_events`。

### 6.3 验证与提交

```text
feat: migrate EEBadge application domains
```

---

## Task 7：迁移业务任务和状态发布

**新增文件：**

- `esp32/components/app/tasks/task_weather.c`
- `esp32/components/app/tasks/task_pomodoro.c`
- `esp32/components/app/tasks/task_codex_usage.c`
- `esp32/components/app/tasks/task_wallpaper.c`
- `esp32/components/app/tasks/task_runtime.c`
- 对应 `.h`

**修改文件：**

- `esp32/components/app/app.c`
- `esp32/components/app/CMakeLists.txt`

### 7.1 写失败测试

验证：

- Weather 定时器自动推进八场景。
- 手势命令立即推进或回退场景并重置自动轮转周期。
- Pomodoro 设置滑动只发送值命令，不在事件 handler 阻塞。
- 所有 Task 只发布状态值，不调用 UI/BSP。

### 7.2 实现与提交

```text
feat: add EEBadge business tasks
```

---

## Task 8：迁移 UI 公共层和页面生命周期

**修改文件：**

- `esp32/components/ui/common/lv_lib_pm.h`
- `esp32/components/ui/common/lv_lib_pm.c`
- `esp32/components/ui/ui.c`
- `esp32/components/ui/CMakeLists.txt`

**新增文件：**

- `esp32/components/ui/common/app_registry.h`
- `esp32/components/ui/common/app_registry.c`
- `esp32/components/ui/common/gesture_router.h`
- `esp32/components/ui/common/gesture_router.c`
- `esp32/tests/host/page_manager_test.c`
- `esp32/tests/host/lvgl_timer_ownership_test.c`

### 8.1 写失败测试

覆盖：

- `build → on_enter → on_leave → destroy` 顺序。
- 切换动画结束前旧页不被提前销毁。
- 页面重入不会残留 timer 或 widget 指针。
- App 注册表只持有公开 UI 描述符。
- LVGL timer handler 仍只有 adapter 所有。

### 8.2 实现

扩展 `pm_page_t`，保留 EEBadge 的注册式页面管理。UI 通过一个全局 LVGL timer
抽取状态队列，并把状态路由到当前 App controller。

### 8.3 验证与提交

```text
feat: add managed EEBadge UI lifecycle
```

---

## Task 9：迁移字体、图片和动画基础设施

**新增目录：**

- `esp32/components/ui/assets/`
- `esp32/components/ui/fonts/corpus/`
- `esp32/components/ui/animations/common/`
- `esp32/tools/fonts/`

**来源：**

- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\software\EEPaki\User\GUI\font\`
- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\software\EEPaki\User\GUI\images\`
- `C:\EEPaki-fw\firmware\esp32-s3-touch-amoled-1.75c\software\EEPaki\User\GUI\animations\page_transition.*`

### 9.1 写失败测试

验证字体语料、生成锁、关键英文文案、图片尺寸和资源哈希。目标固件当前以英文显示，
不能包含缺字方框。

### 9.2 实现与提交

资源文件进入 UI 组件，生成工具进入 `esp32/tools/fonts`，禁止 Domain 引用资源。

```text
feat: add EEBadge UI assets and fonts
```

---

## Task 10：迁移 Launcher 和 Wallpaper

**新增文件：**

- `esp32/components/ui/pages/page_launcher.c`
- `esp32/components/ui/pages/page_launcher.h`
- `esp32/components/ui/apps/wallpaper/` 下 View、Controller、公开描述符
- `esp32/components/ui/animations/wallpaper/`

### 10.1 写失败 framebuffer 测试

覆盖 Launcher 两页、按压态、进入/退出 Wallpaper、页面指示点和 466×466 圆盘外
像素检查。

### 10.2 实现

保留 Pico 模式触控和生命周期。Launcher 只调用 App 的公开 UI 描述符，不直接访问
业务状态。

### 10.3 验证与提交

```text
feat: migrate launcher and wallpaper UI
```

---

## Task 11：迁移 Weather 八场景与动画

**新增文件：**

- `esp32/components/ui/apps/weather/` 下 View、Controller、公开描述符
- `esp32/components/ui/animations/weather/weather_scene.c`
- `esp32/components/ui/animations/weather/weather_motion.c`
- 对应头文件和测试

### 11.1 写失败测试

覆盖：

- 八场景全部可达。
- 自动轮转。
- 左右滑动切换并重置轮转时间。
- 页面离开后自动 timer 停止，返回后恢复。
- 英文文案完整。
- 大天气图标与最新 Simulator 基线一致。
- 动画只消费渲染状态，不依赖 Provider。

### 11.2 实现与提交

```text
feat: migrate animated weather showcase
```

---

## Task 12：迁移 Codex Usage 和 Pomodoro

**新增文件：**

- `esp32/components/ui/apps/codex_usage/`
- `esp32/components/ui/animations/codex_usage/`
- `esp32/components/ui/apps/pomodoro/`
- `esp32/components/ui/animations/pomodoro/`

### 12.1 写失败测试

Codex Usage 覆盖 Demo 数据、刷新态、长文本和页面切换。

Pomodoro 覆盖：

- 默认页。
- 开始、暂停、恢复、重置。
- 打开时间设置并连续滑动。
- 设置动画期间不重启、不访问已删除对象。
- 页面退出和返回后的状态恢复。
- 全英文文案和字体覆盖。

### 12.2 实现与提交

```text
feat: migrate codex and pomodoro UI
```

---

## Task 13：全量回归、构建和实机升级

**修改文件：**

- `esp32/README.md`
- `docs/architecture/firmware-architecture.md`
- `docs/reports/2026-07-25-firmware-migration-report.md`

### 13.1 自动化验证

```powershell
.\esp32\tests\run-tests.ps1 -Suite all
.\esp32\tools\doctor.ps1 -Port COM3
.\esp32\tools\build.ps1 -Clean
```

要求：

- 全部测试通过。
- 架构违规为 0。
- ESP-IDF clean build 成功。
- 记录 ELF/BIN 大小与 SHA-256。

### 13.2 烧录与启动诊断

```powershell
.\esp32\tools\flash.ps1 -Port COM3
.\esp32\tools\monitor.ps1 -Port COM3
```

检查：

- 版本为当前本地提交。
- 无 brownout、watchdog、Guru Meditation、stack overflow。
- Launcher 正常进入。
- Weather 自动与手势切换。
- Pomodoro 设置连续滑动不重启。
- 页面全屏刷新流畅。

### 13.3 报告与本地提交

报告必须列出：

- 所有本地提交。
- 架构门禁结果。
- 构建命令、产物路径、大小和 SHA-256。
- 烧录端口与启动日志结论。
- 需要用户执行的实机视觉验收清单。
- 明确说明远端未 push。

本地提交：

```text
docs: report EEBadge firmware migration
```

---

## Task 14：推送前停点

执行：

```powershell
git status --short
git log --oneline origin/main..HEAD
git diff --stat origin/main...HEAD
git ls-remote origin refs/heads/feature/eebadge-firmware-port
```

必须满足：

- 工作区干净。
- 远端仍不存在该开发分支。
- 不执行 `git push`。
- 向用户报告完整提交范围并请求单独的推送确认。

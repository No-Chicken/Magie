# EEBadge 固件迁移设计

日期：2026-07-25

状态：待书面评审

目标分支：`feature/eebadge-firmware-port`

## 背景

现有 EEPaki 固件已经实现 Launcher、Wallpaper、Weather、Codex Usage 和
Pomodoro，并具有可工作的显示、触摸、构建、烧录和调试流程。但其目录和组件身份
沿用 Power-Pico。EEBadge 仓库将成为后续真实协作仓库，因此迁移不能只重命名目录，
必须按 EEBadge 的原生 ESP-IDF 组件边界重新组装。

本设计采用“严格分层重新组装”。目标是让 EEBadge 成为唯一实现工程，同时保持现有
可见行为、触控路径和动画效果。

## 目标

1. 以 EEBadge `main@6e2ea1a3dabcdaa7b24280ebcc3853bec5bd6569`
   为 Git 与架构基线。
2. 在 `C:\EEBadge-fw` 独立管理环境、源码、构建产物和固件。
3. 保持 EEBadge 的 `main / bsp_eebadge / app_events / app / ui` 组件图。
4. 将 EEPaki 功能按职责迁入，而不是复制 Power-Pico 顶层结构。
5. 保持 EEPaki 仓库 `simulator/` 源码零修改、零编译依赖。
6. 完成自动化门禁、全量构建、COM3 烧录和实机验收准备。
7. 维护长期架构文档，后续变更先更新文档再扩展实现。

## 非目标

- 本阶段不实现 Wi-Fi、蓝牙或真实天气服务；继续使用内置 Demo Provider。
- 本阶段不修改手机 App 和硬件设计。
- 本阶段不启用 OTA。
- 本阶段不向远端 push。
- 不在目标仓库保留 Power-Pico 兼容目录。

## 设计决策

### 1. 组件边界

采用 `docs/architecture/firmware-architecture.md` 中的依赖图。`app` 和 `ui`
互相不可见，所有跨层通信进入 `app_events`。

### 2. 迁移粒度

迁移单位是 Domain、Provider、任务、UI App、动画和资源，不是旧目录。每个迁移
模块先确定目标组件和公共接口，再移动实现。无法明确归属的代码先停留在来源工程，
不得放入 `main` 或建立通用杂物组件。

### 3. 通信模型

- 高频业务状态使用 `app → ui` 队列。
- 触控产生的业务命令和系统广播使用 `esp_event`。
- 页面内部导航仍由 UI 页面管理器处理。
- 业务命令执行后，由业务层发布新的状态快照；UI 不直接修改 Domain。

### 4. UI 组装

系统页面和业务 App 分开。Launcher 只依赖各 App 的公开 UI 描述符；业务 App
之间不能互相 include。动画与 View 分离，Controller 将消息转换为渲染状态。

### 5. BSP 组装

沿用 EEBadge 自写 BSP 和 CST9217 本地驱动。EEPaki 中已验证的显示性能参数仅在
测量和对比后合并到 `bsp_eebadge`，不重新引入 Waveshare 整体 BSP。

### 6. 兼容性

行为兼容通过测试、截图、资源哈希和实机路径保证，不通过旧目录或旧 target 名称
保证。需要保留的公共数据模型可提供受控适配函数，但适配函数必须位于其拥有的组件。

## 迁移顺序

1. 构建并运行未修改的 EEBadge 基线。
2. 建立架构、来源和构建门禁。
3. 完善 BSP，在目标板验证显示、触摸和刷新性能。
4. 迁移 `app_events` 的类型化消息。
5. 迁移 Domain、Demo Provider 和业务任务。
6. 迁移 UI common、页面管理器和 Launcher。
7. 按 Wallpaper、Weather、Codex Usage、Pomodoro 顺序迁移 UI App 与动画。
8. 迁移字体、图片和生成工具。
9. 执行主机测试、ESP-IDF clean build、COM3 烧录和启动诊断。
10. 汇总本地提交供用户确认；确认后才允许 push。

## 风险与控制

- **跨层泄漏**：静态 include 与 CMake 门禁阻止。
- **LVGL 重启或悬空对象**：生命周期测试和唯一 timer handler 门禁阻止。
- **显示卡顿**：BSP 级刷新统计、局部 invalidate 和缓冲策略对比。
- **动画不一致**：Simulator 行为基线、确定性 framebuffer 测试和实机验收。
- **字体乱码**：字体语料、生成锁文件和缺字扫描。
- **来源漂移**：记录来源提交、文件映射和 SHA-256。
- **未来合并困难**：直接基于 EEBadge Git 历史开发，不在 EEPaki 仓库中模拟目录。

## 完成定义

- 目标目录不存在 Power-Pico 顶层结构。
- 架构门禁对故意制造的跨层依赖能够失败。
- 所有业务功能从 EEBadge 固件启动并可操作。
- Weather 八场景可自动轮转并可手势切换。
- Pomodoro 设置滑动不重启。
- 页面切换和动画性能达到当前已验证固件水平。
- ESP-IDF clean build、烧录和启动诊断通过。
- 产出固件路径、大小、SHA-256、提交列表和实机验收清单。
- 远端仍未发生任何修改，直到用户单独批准 push。

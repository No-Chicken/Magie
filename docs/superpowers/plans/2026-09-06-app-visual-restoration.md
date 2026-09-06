# App 原有视觉恢复计划

> 使用 executing-plans 执行；按 dispatching-parallel-agents 将三个独立 App 视觉拆分，主任务负责共享字体、构建、测试和硬件。

**目标与已确认设计：** 用户实机拒绝 `53f4ba6` 的通用文字/按钮页面，并明确选择「恢复各 App 原有视觉，接入 main 导航」。以 `88c6ab1` 中原 App view/animation/assets 和锁定模拟器截图为视觉来源，迁为 main MenuHost 局部 View。保留 main Launcher、Home/Sheet、KEY/Back 和单一 LVGL 所有权。原环形长按退出不恢复为导航入口；原应用视觉动画可在当前 View 生命周期内运行。

**根因：** 之前仅保留业务命令和数据，把环形计时、额度环及天气纸艺场景改成通用 UI。功能回归不能证明视觉保真。

## 文件职责

- `ui_menu_pomodoro.c/.h`：原橙色/蓝色环形计时、大数字、主操作/重置和圆点；点击时间进入原风格时长编辑子 View。保留暂停确认、旧序号/阶段和回绕防护。
- `ui_menu_codex_usage.c/.h`：原额度环、字号/配色/位置、Tokens 页、刷新和局部翻页；main 导航返回。
- `ui_menu_weather.c/.h` 及局部艺术资源：原纸艺场景、色彩和天气动画；资源只归当前 View 所有。
- `ui_menu_apps.c`：三个独立 View 的 typed state 路由，不再通用绘制。
- `fonts/ui_app_visual.*`：原应用字体的精简子集/字号接口，共享 `const lv_font_t *ui_app_font(unsigned size)`；main 框架字体不替换。
- parent 统一修改 CMake、strings.csv 与真实 LVGL 测试。

## 实施与验证

- [x] 补真实 LVGL 视觉结构回归：计时与额度必须有可见环、大数值；天气必须有原场景图像；截图对照原模拟器。
- [x] 分别迁入三个 App 的原视觉；只使用 main Host 生命周期和当前 AppBridge，不恢复旧 app_registry/gesture_router/controller/global screen。
- [x] 保留现有业务测试覆盖。编辑器防旧状态、失败保留、极值、语言切换、KEY 和重复销毁必须继续通过。
- [x] 原天气图片采用无损存储缩减，逐字节验证展开像素；不改变 Wallpaper/GIF wire contract。
- [x] 核对英文/中文/日文截图，圆屏边界、点击区域、页面动画销毁和文字字体。
- [x] Suite all、Host 相关回归、V1/S3 构建与槽容量检查、独立审查、普通提交。
- [x] 沿用本轮已校验的 Pet 新备份和隔离布局，仅更新 app，采集启动日志并再次请求用户实机确认。
- [ ] 用户确认修复版三 App 的物理视觉、触摸和 KEY 验收通过。

## 硬件与数据

设备现为 main `53f4ba6` 临时隔离布局，monitor 已关闭。唯一当前 Pet 恢复备份是 `.cache/launcher-53f4ba6-hardware/current-full-16mb.bin`，原 Pet `840fdfd`，SHA256 `5484c7c20e8e0e420ac581c20158082cda62ed0d43ad03d781779f3ddd196ed0`。未经新的数据状态核对不得用旧快照恢复。修复后的刷写在当前隔离 main factory 内更新 app，保留当前临时 NVS/storage 及所有原 Pet 保护区。

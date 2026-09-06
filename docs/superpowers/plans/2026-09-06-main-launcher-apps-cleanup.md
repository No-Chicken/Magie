# Main Launcher 应用恢复与旧实现清理计划

> **For agentic workers:** Use superpowers:executing-plans to implement this plan task-by-task. 独立只读清点使用 dispatching-parallel-agents；主任务负责修改与验证。

**Goal:** 将分支已有天气、番茄钟、GPT/Codex 额度功能完整映射到 main Home/MenuHost，删除旧 Launcher 专属实现。

**Architecture:** 延续用户此前明确批准的 main Home、三位置 Sheet、MenuHost 局部 View、KEY 返回、单一 LVGL 所有权。业务 domain/tasks 和 app_bridge 保留；清理旧 app_registry、旧独立 screen/controller、旧全局设置浮层与独占资源。天气随机/额度演示数据源保持明确演示标识。

**Tech Stack:** ESP-IDF 5.5.4、LVGL 9、C、PowerShell、真实 LVGL 主机回归。

## 约束

- 不吸收新的 main 提交，不 rebase/force-push，不触碰其他工作树或实机。
- main 的 Wallpaper/GIF、EEGF/EENV/BLE、BSP 显示和生命周期不改变。
- 旧 Launcher 的返回手势、注册表、独立页面不保留为运行时回退。
- 删除对应历史测试必须记录退役范围；保留 domain/协议测试，现行 Suite all 继续验证新 UI。
- 不提交缓存、构建目录、镜像和日志；历史报告保留为历史，不重写 Git 历史。

## 功能映射

| 原功能 | 新入口与行为 |
|---|---|
| Wallpaper | main Home 静态图、长按进入 GIF、main 素材管理 |
| Weather | MenuHost 天气；温度、条件、描述、指标、湿度、错误状态，明确演示数据 |
| Pomodoro | MenuHost 番茄钟；倒计时、阶段、轮次、开始/暂停/重置，以及 00:01–99:59 自定义当前阶段时长 |
| Codex Usage | MenuHost GPT/Codex 额度；当前窗口与周用量、Tokens 页、状态与刷新，明确演示数据 |
| Settings / Transfer | 保持 main 原生设置和升级与传图入口 |

## Task 1: 当前菜单中的完整业务交互

Files: `esp32/components/ui/pages/menu/views/ui_menu_apps.c`、`ui_menu_model.c/.h`、
`ui_menu_root.c`、`esp32/components/ui/i18n/strings.csv`、生成翻译/字体、
`esp32/tools/ui_tests/test_menu_apps.c`。

- [x] 先扩展真实 LVGL 测试：按标签定位控件，点击设置并验证 1 秒和 99:59、自定义零值禁止保存、返回后仍可操作；断言额度状态/页切换和天气错误状态，验证 inactive 期间不派发命令。
- [x] 运行 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/integration/main-ui.test.ps1`，确认新能力的断言失败。
- [x] 实现 main 控件/字体角色的应用 View 与自定义时长子 View。字段只从匹配类型的 app_ui_msg 更新；窗口销毁后丢弃状态。设置进入时暂停计时，保存通过 APP_UI_CMD_POMODORO_SET_DURATION 下发 phase/seconds。
- [x] 菜单为番茄钟与 GPT 使用可辨识文字标识，保留 main 滚动、圆球反馈和激活/返回路径。
- [x] 更新 strings.csv 并执行 `gen_i18n.py`、`tools/generate_ui_fonts.ps1`。用真实 LVGL 验证中英日字体、菜单进入/KEY 返回、重建、无跨 APP 状态污染；查看生成的 UI 截图。

## Task 2: 删除旧 Launcher 专属闭包

- [x] 根据独立清点结果核对 git tracked 文件与当前生产/测试 CMake 引用，生成准确删除清单。
- [x] 删除旧 Launcher、旧 app_registry、旧 UI apps/controllers、旧 gesture_router/设置浮层及独占动画/字体资源。共享 app domain、bridge、main UI helpers 和协议/存储代码不因名称相似而删除。
- [x] 删除只测试被移除旧 UI 的目标与脚本；保留领域/桥接与协议测试。修正测试清单与维护文档，保证不存在引用已删除实现的可执行测试入口。
- [x] 使用 `rg` 检查生产源码无旧 Launcher 路由/注册/图标接口残留；历史文档注明旧架构已退役。

## Task 3: 验证与交付

- [x] `powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite all`。
- [x] 在进程级设置 `PYTHONUTF8=1`、`PYTHONIOENCODING=utf-8`，构建 `eebadge_v1` 与 `eebadge_s3`，校验编译闭包和槽容量。
- [x] `git diff --check`，核对删除清单与提交文件，记录通过项和演示数据限制，普通提交；不烧录或推送。

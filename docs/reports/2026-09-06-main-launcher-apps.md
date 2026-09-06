# Main Launcher 应用恢复验收

本轮在 `codex/integrate-main-dev-hybrid`、基线 `88c6ab1` 上完成应用迁入和旧 Launcher 清理。沿用已合入的 main Home / Sheet / MenuHost，没有再合并 main。源码验证不涉及烧录、COM4、BLE 或手机操作。

## 功能映射

| 功能 | 当前入口与交互 |
| --- | --- |
| Wallpaper / 动图 | main Home 静态素材、长按进入 GIF、原生浏览和删除；本轮未改显示、格式或 BLE |
| 天气 | 新菜单「天气」；温度、条件、描述、指标、湿度、错误状态 |
| 番茄钟 | 新菜单「番茄钟」，圆球以 25 标识；开始、暂停、重置、5/25/50 分钟预设；设置当前阶段 00:01–99:59 时长，区分专注/短休息/长休息和轮次 |
| GPT / Codex 额度 | 新菜单「GPT 额度」，圆球以 GPT 标识；窗口/周用量、Tokens、状态、刷新、前后翻页 |
| 设置、游戏、升级与传图 | 保持 main 对应入口；游戏仍为 main 占位页 |

子 View 使用 main 局部栈和 KEY / Back 返回，业务状态留在 domain/tasks。天气和额度的 provider 仍为演示数据，界面明确标记；本轮没有接入真实天气服务或账户额度。

## 清理

删除 80 个旧 UI 文件、23 个专用测试/工具文件，撤销 11 组旧 UI Host targets；四份混合历史审计迁入不可作为通过项执行的 historical 目录。逐项路径见 [删除清单](../handover/2026-09-06-launcher-retirement.md)。

旧 app_registry、gesture_router、独立页面/controller、设置浮层、动画、资源和 EEPaki 字体已移除。AppBridge 删除旧 Launcher payload，只保留空数值槽，其他 ID、消息版本及 464 字节 ABI 不变。来源导入器不再恢复旧 UI。共享业务、协议、存储组件保留；原 BSP 图片测试拆为独立文件继续运行。

## 验证结果

- `tests/run-tests.ps1 -Suite all`：10/10，0 failures；这是 main 合并后现行产品 Suite，不是交接时的旧 35 项审计。
- 真实 LVGL 测试覆盖三应用命令、消息类型隔离、语言切换、KEY 返回、重建，以及自定义时长最小/最大值、零值禁止保存、投递失败、旧序号、运行中快照、跨阶段和序号回绕。
- 中英日时长编辑器截图已检查，并加入选择器不与保存按钮重叠的几何断言。截图位于本地忽略的 `esp32/build/ui_tests/`。
- `tests/host/app-events-host.test.ps1`：退出码 0；剩余 Host targets 构建和运行通过。补齐 fake LVGL 的真实兼容类型，强化 main 页面销毁顺序、快速切换和定时器唯一所有权断言。
- EEGF shared conformance：15 source hashes、13 manifest hashes、5 native positive fixtures 校验通过；本轮未修改 wire contract 或 fixtures。
- 独立审查发现的阶段交界问题已修复：编辑器只在暂停命令投递成功后打开，等待新序号且已暂停的状态初始化。复审无新的阻塞项。

| Profile | 构建 | App 大小 | 槽容量 | 剩余 |
| --- | --- | ---: | ---: | ---: |
| eebadge_v1 | 通过 | 1,970,176 B | 2,097,152 B | 126,976 B |
| eebadge_s3 | 通过 | 1,970,176 B | 4,194,304 B | 2,224,128 B |

构建为本轮最终源码的增量构建，非新的 clean build。构建前进程启用 UTF-8；构建脚本校验来源摘要与槽容量。测试日志和构建产物保留在忽略目录，不提交。

本轮未做新的实机显示或触控验收；之前硬件验收记录不代表本轮新增时长编辑器已经过实机验收。

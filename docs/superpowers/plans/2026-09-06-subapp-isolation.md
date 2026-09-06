# 子 App 隔离与 Launcher 乱码修复

用户已明确要求：原 App 逻辑封装为子 App，通过入口接入新 Launcher；迁移原配置；进入后下滑返回 Launcher，对齐 main Wallpaper。保持 main 双绘制线程、Home/Sheet/MenuHost 和单一 LVGL 所有权，不恢复旧 Launcher。

## 已确认根因

f8427cc 为容量启用了 main 与 App 的 LVGL 压缩字体。LVGL 9.5 的 fmt_txt 解码器共享全局 RLE 状态，而实机启用两个 draw unit；桌面测试是 OS_NONE 单线程。真实解码器中注入一次第二字形解码，首字形 1620 像素中 1429 像素错误。用户确认开机即乱码，图案实际是文字占位入口 GPT 与 25。

## 实施

- [x] 恢复 main 非压缩字形渲染与原字体角色。框架字体字符集只覆盖框架文案；App 字体和文案归子 App。移除全局 LV_USE_FONT_COMPRESSED 变更，不通过减少 main draw unit 回避问题。
- [x] 子 App 字体若需节省 Flash，只在载入阶段展开独立资源，渲染阶段使用普通不可变字形，不共享 RLE 状态。验证原字形像素、双线程及 Main/App 字体隔离和容量。
- [x] 将三个子 App UI、图片及字体迁入 subapps 模块，公开唯一 entry/state 接口，main Launcher 仅按 App id 打开入口。保留原 task/domain/provider，不重新初始化后台任务。
- [x] 迁移配置契约：Pomodoro 25/5/15 分钟、1–5999 秒、RAM 配置及后台计时；Weather 每次打开随机、关闭结束会话；Codex 原 demo provider。全局语言/亮度/音量继续 main 服务。原来没有的 NVS 配置不臆造迁移。
- [x] 替换 GPT/25 文字占位图标，明确番茄钟与额度入口。
- [x] 统一子 App 背景/handle 下滑返回 Launcher 根，KEY 保持层级返回；滚轮编辑及横向翻页保留，一次手势只返回一次。真实 pointer 测试覆盖，不能依赖硬件关闭的 gesture recognition。
- [x] 全套回归、双板型构建、源码/分区验证后 app-only 烧录 64dc446；当前隔离布局与 Pet 备份不变，启动日志观察约两分钟无崩溃。
- [x] 用户确认除返回方向外其他没有问题；文字/图标、原 App 显示和功能不再调整。
- [x] 按用户纠正改为上滑返回，真实 pointer 回归和 Suite all 通过，v1 构建并 app-only 烧录 60f6274。
- [x] 用户回复“确认正常返回”，修订后的上滑返回实机验收通过。

# Follow main：黑白子 App 合并验收

## 范围与基线

本次将远端 main `658f8a2402174395b38296f342993752a2e07d55` 合入 `codex/monochrome-subapps`，合并前本地提交为 `a7260d21f55363d7b51dcce0451010b1855f1ebb`。2026-09-07 完成前再次通过 `git ls-remote origin refs/heads/main` 确认远端未变化。

main 新提交 `2fae574` 按原框架移植菜单页面、恢复字体并保护 OTA 交互；`658f8a2` 为合并提交，树与 `2fae574` 相同。此次采用 main 的原生工程、MenuHost/View/svc 分层及公共入口，将本地已批准的黑白视觉迁入其三个现有 View。

## 与 main 一致的框架

- 原生 ESP-IDF CMake、完整 BSP、app、app_bridge、svc、Kconfig、分区表、依赖锁与公共 UI 头文件保持 main 版本。defaults 仅补齐 main 关机页本来就引用的 Montserrat 28 开关，见下文构建发现。
- 依赖锁使用 main 的 ESP-IDF 6.0.2；默认 eebadge_v1、ESP32-S3、16 MB Flash。分区为双 3 MiB OTA 槽和 9 MiB storage，storage 从 `0x610000` 开始。
- App 位于 Launcher 下的 MenuHost View 层；业务状态由 main 已有 svc 管理，LVGL 对象由 View 管理。没有旧 Launcher、子 App 注册表、额外业务运行时、字体加载器或新的公共导航接口。
- 字体继续使用 main 的 Deng/Montserrat 四字号角色及未压缩 4bpp 生成流程。仅按实际词条重新生成字库，四字号补充温度符号；共有字形没有改样式。
- Wallpaper、显示驱动、生命周期和 OTA 导航保护沿用 main。壁纸继续使用 main EEGF 播放器和现有 wire contract。

## 保留的逐项差异

1. `ui_menu_pomodoro.c`：黑白实心计时盘、原生弧线及四位滚轮编辑器；调用 main 番茄钟服务，仅在可见时间或状态变化时更新显示。
2. `ui_menu_codex_usage.c`：简化黑白额度数字/进度条，移除多余 Ready/plan 文案；刷新按钮完整容纳中英日文字，使用 main 额度服务。
3. `ui_menu_weather.c`：八种天气由原生控件绘制，无彩色大贴图；使用 main 天气服务及现有字体/控件。
4. `ui_menu_host.c`：保留用户验收过的子 App 空白处上滑返回 Launcher；实现为 Host 私有输入处理，复用现有 reset，保护滚轮、横向翻页、异步销毁和 OTA 锁定；公共头文件与 main 相同。
5. `strings.csv` 和四份 CJK 字库：删除两个无用词条、补温度格式；生成工具及字体入口与 main 相同。
6. `ui/CMakeLists.txt`：删除天气图片源和 UI 不再使用的直接 zlib 依赖；壁纸播放器自己的压缩依赖保留。
7. `ble_ota.c`：保留不重复请求 DLE 的内部修复。已核对 main IDF 6.0.2 的 NimBLE 在应用连接回调返回后自动请求 DLE；不新增协议、API 或版本兼容分支。
8. `gif_bank.c`：保留逐帧范围、整数溢出及非对齐访问防护；不改变 main EEGF 格式/API。保留对应一致性 fixtures 与宿主测试。
9. UI 测试：以生产 View 和 main svc 验证黑白页面、导航、语言、按钮边界及生命周期；Windows runner 自动定位 MSVC，沿用原测试入口。
10. 文档及 Pencil 黑白设计源：保留设计依据、协议 fixtures 和本次验证记录；不参与固件运行。
11. `sdkconfig.defaults`：补 `CONFIG_LV_FONT_MONTSERRAT_28=y`。main 关机页取消按钮引用该字号，但默认未启用，原生 clean build 因未声明符号失败；宿主配置已启用，因而宿主测试不暴露此缺口。保留 main 原页面、符号和字号，只补构建配置，未更换字体。

## 清理

删除旧彩色天气生成器/manifest/图片数组/解码接口、旧业务 domain/runtime/bridge、旧 Launcher 与 App 注册层、额外板型适配和旧 profile 构建/烧录包装脚本。此前草稿保留的双 profile 兼容方案已撤销，严格使用 main 的工程配置；此前双板构建结果不作为本次最终版本证据。

## 验证

- main 框架路径、公共头文件及依赖锁与 `origin/main` 差异为空；defaults 仅有上述字体启用项及说明。
- `cmd /c esp32\tools\ui_tests\run.cmd` 成功：UI、menu services、BLE stop、settings、asset picker、assets service 六个测试目标全部通过。
- 39 张三 App 截图均为灰阶（RGB565 通道量化容差 8）；已检查番茄钟、额度、天气与滚轮编辑器预览。
- 与 main 对照，四字号合计 1,436 个共有字形的解码像素和度量逐一一致；四字号均有温度符号。
- EEGF bank 测试 16/16；共享 fixtures 一致性测试 5/5，`device_access=0`。
- 独立审查发现的运行中切换语言后 Pause 被全屏重译覆盖问题，已先复现失败，再修复动态 i18n tag，完整回归通过；最终审查无剩余实质问题。
- 固件原生 ESP-IDF 6.0.2 全量构建通过，完成 2,182 个构建步骤，退出码 0；签名镜像大小 `2,035,712` 字节（`0x1f1000`），3 MiB OTA 槽剩余 `1,110,016` 字节（`0x10f000`，约 35%）。
- 验证镜像 SHA-256：`6ef322ebc022c3710c76702b996c9a47ca2f327c9de7dc336a940d7e77dbc86b`。镜像来自本次合并提交前的最终源码工作树，未烧录。

本机长工作树路径触发过 Windows `CreateProcess` 命令长度限制。最终构建通过原生 `idf.py` 传入 `-D CMAKE_NINJA_FORCE_RESPONSE_FILE=ON`，由 CMake/Ninja 将参数放入 response file；该选项仅存在于本地构建缓存，不修改固件工程。构建使用独立的 `-B` 与 `SDKCONFIG` 绝对路径，从版本化 defaults 生成配置，未复用设备旧 profile。

验证日志、SDK、构建目录、截图与固件产物均留在本地忽略目录，未纳入提交。fixtures 是既有协议测试输入，不是构建产物。

## 验收边界

本轮没有烧录、清除设备数据或进行 BLE/显示性能实机验收。GPT 额度和天气仍为 main 服务提供的演示数据。宿主测试不能证明实际刷新流畅度、BLE 时序或掉电恢复。

新 main 分区与旧设备布局不同，后续烧录应按 main 的分区迁移流程单独安排。本次仅完成当前集成分支的本地合并；合并回 main 和推送远端仍需用户单独批准。

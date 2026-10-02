# LVGL UI 主机回归

仅编译本地 x64 程序，不连接串口、不启动 BLE、不写设备。使用真实 LVGL、页面管理器、KEY 分发、Home/Panel、GIF、充电/关机页、素材删除面板、Sheet、Menu Host/Root/View、TinyRT 应用页及绘制器和字体；`shims` 替代 ESP 类型/日志，服务桩替代 BLE 快照及桌面不存在的素材分区/PMIC/亮度音量硬件。断言失败返回非零，截图输出到 `build/ui_tests/*.bmp`。

## 运行

先按工程根目录说明使用绝对路径的 `build_utf8.bat build` 准备依赖，再从 esp32 目录执行（需 CMake、Python 和 MSVC；脚本自动定位 MSVC 并生成翻译表）：

```powershell
cmd /c tools\ui_tests\run.cmd
powershell -NoProfile -ExecutionPolicy Bypass -File tools/ui_tests/render_transfer_previews.ps1
```

`run.cmd` 通过 vswhere 定位带 C++ 工具的 Visual Studio，使用 x64 MSVC、PATH 中的 CMake 与 NMake。`build/ui_tests` 应使用同一 CMake 生成器；从其他生成器迁移时先将旧构建目录移出。测试配置与固件配置分离，固件不包含截图功能和测试桩。

先初始化 `esp32/tinyrt` 与 `esp32/tinyrt-sdk` 两个子模块；UI 测试直接使用 `esp32/tinyrt/runtime/include` 的帧定义。`run.cmd` 顺序运行 `ble_stop_tests`、`ble_management_tests`、`settings_tests`、`power_service_tests`、`app_draw_tests`、`draw_prefix_tests`、`ui_tests`、`asset_picker_tests`、`assets_service_tests` 九个程序。

`ble_management_tests` 抽取生产管理回复函数，用真实 TinyRT 分片接收器核对 250/256 字节回复，注入通知缓冲不足、断开、旧事件迟到和 timer 清理失败；验证每次最多两片、成功才推进游标、5 秒绝对截止以及先 join timer 再释放 NPL 事件。平台替身不验证实际空口吞吐。

`ui_tests` 和 `asset_picker_tests` 的源文件显式依赖生成的 `common/lv_i18n.h`。插入 CSV 词条会改变后续枚举编号，这条依赖保证增量构建同步重编翻译表与使用方，即使 MSVC 头文件依赖扫描未记录该头文件，也不会混用新旧编号。

预览脚本将本次测试产生的搜索、固件传输、失败 framebuffer 按原始像素拼成 `build/ui_tests/transfer_preview.png`，仅裁掉圆屏外区域；同时保存原尺寸 PNG 和资源传输 PNG。画面状态/百分比来自测试桩，非设备实传照片。

## 覆盖与边界

- `app_draw_tests` 直接编译生产 `ui_app_draw.c`，通过实际 framebuffer 像素检查圆角矩形透明角、完整/空圆弧和真实字体文本框裁剪。字号来自产品现有字体，UTF-8 合法不代表任意 Unicode 字形均有收录。
- `draw_prefix_tests` 在 RGB565/RGB888 Canvas 上，将生产渲染器与冻结的原始完整重放实现逐字节比较，覆盖 154 组画布结果和 56 组真实 LVGL 调用次数。验证局部区域完全覆盖时省略前序命令、保留后续叠加，以及无效区域/图像、部分覆盖、不同尺寸多图的回退；冻结夹具独立于生产覆盖判断，绘制包装调用真实 LVGL。绘制仍须在借用帧复用前完成；这不验证异步硬件加速或板上帧率。
- `test_ui_apps.c` 用真实 pointer 和生产事件入口验证顶部宿主返回及实体短按：事件线程只投递，页面重建等到 LVGL 执行；连续两次返回只停止一次、触摸不传给 guest、不会自动重新启动，覆盖 12 次重新进入。TinyRT 服务为可控桩，正常退出保存本身另由 core/SDK 的真实 WAMR 测试覆盖。
- 相同绘制命令下更新 RGB565 图像时，实际 LVGL flush 仅覆盖 256×240 图像区域；局部结果与完整重绘逐字节对比，覆盖图像上的叠加图元、控件/位置变化和原页会话替换。截图为 `apps_bitmap_partial.bmp`，不代表板上帧率。
- `power_service_tests` 直接编译生产 `svc_power.c`，以 BSP 桩替代设备访问；检查电源默认参数、未装配设备、单项配置失败后继续应用其余项、返回首个错误、失败后重试、成功后幂等及配置失败时仍可读取电池状态。不验证实际充电电流或 PMIC 寄存器。
- `test_font_pixels.c` 输出四字号全部字形的真实 LVGL 解码 A8 像素及度量到 `build/ui_tests/font_pixels.bin`。黑白迁移仍使用 main 未压缩字体；与 658f8a2 的 1,436 个共有字形逐像素、逐度量一致，并在四字号增加温度符号。新增/删除词条会改变总输出，不能把旧 hash 当作新词条的固定基准；主机像素一致不代替板上验收。

- 验证菜单仅保留四项；实际 pointer 点击/横拖驱动循环轮播，侧边一步、首尾归位、白球按压缩小与恢复、退出后取消中心延迟动作。
- 中心相邻两图标双向渐变，其他图标保持白色；中间态截图 `menu_gradient.bmp`。
- 生产 Home/Panel 蓝牙按钮打开统一接收 View；导航中断取消待打开请求。搜索、两类接收、失败及成功状态禁止下拉；取消停止通道和轮询并回 Menu，Menu 恢复下拉。
- 设置版本只读；四种母语选项、保存失败保留语言、左右滑逐级返回；列表竖向锁轴后横移不误退；恢复确认取消/失败留页、成功回 Home，重新打开快捷面板同步默认亮度和音量；4 层嵌套与满栈拒绝。
- 语言服务先保存后切换、保存失败不切换；语言码到 UI 初始化映射；Menu 选到游戏后跨 Sheet 收放、子页退出、Home 销毁重建仍停在游戏。
- 持续按压时经过 HOME 坐标不清栈，最终返回 Home 才清栈。
- 搜索图标圆周运动、连接后停止、未知长度转为 0%、两类接收图标/进度、成功/失败图标及指定颜色。
- 连接提示立即显示“已连接.”，点号每 600 ms 按 1→2→3→1 循环；连接图标立即居中、保持完全不透明且静止，断开重连重置点号，真实 Home 的三语言重译保留节奏，接收后恢复正常文案。不同图标或颜色先淡出再切换；快速状态合并到最新目标，进度/语言刷新不重播，旧 screen 退场期间图标动画和点号均已停止。通用淡出回调上下文隔离、取消不影响其它对象/位移、从当前透明度恢复。
- 取消按钮暗红；100% 接收不启动成功倒计时；两类成功点击立即执行及 5 秒自动执行且不重复，新传输/销毁撤销旧倒计时，真实 Home 语言通知保留秒数。成功截图为 `asset_success.bmp` 和 `firmware_success.bmp`。
- 搜索满 30 秒显示超时和红色失败图标、隐藏进度，取消按钮倒计时 5 秒自动退回上一层，手动取消立即返回；验证重进、三语言重译不重置期限、连接/接收取消倒计时、断开重新计时、停止失败留页，以及 destroy 停止回调且不改退场控件。
- 搜索区域像素检查：无蓝色尾迹，仅保留放大镜运动；删除圆点不改变其他控件坐标。
- 历史状态隔离、两次轮询之间已经完成的短传输、固件/素材交替、重入以及 30 次创建/卸载/销毁。
- 全部翻译通过五个字号角色选择后均有实际字形，菜单/传输及设置 iconfont 码点无缺失。
- KEY 在 Home 逐层退出普通菜单；菜单里长按不锁定，纯 Home 长按建立触摸拦截层，触摸和短按保留锁定，再次长按解锁。接收页（含成功页）屏蔽三种 KEY，成功按钮和倒计时仍有效；锁定截图为 `home_locked.bmp`。
- `test_ui_events.c` 从生产 `ui.c` 在 CMake 配置时提取事件处理和轮询实现，使用真实 `app_bridge` 事件类型，验证快捷入口展开期间插线不会抢占 Home；等待、连接、固件/素材接收和失败期间插拔电源、三种 KEY、真实手势及 15 秒空闲都不能离页。停止服务失败后取消留页，成功取消后恢复充电导航。
- `test_system_pages.c` 验证关机文案在旋钮右侧居中，EN/ZH/JA 不重叠、英文完整单行；页面尚未成为 active screen 时，语言通知仍重译其自身控件，destroy 后通知无操作。截图为 `shutdown_en.bmp`、`shutdown_zh.bmp`。
- 真实 `lv_lib_pm` 深层历史 → 空闲充电 → KEY 短按返回 Home 并清栈；插线充电保留原页面历史。KEY 分发在全局切屏加载期间不导航，充电页长按/双击不动作；重复进入不覆盖最初进入原因，非充电页调用充电返回为空操作。
- `asset_picker_tests` 覆盖未选中禁删、左右浏览保留多选、按稳定素材身份删除、失败保留选择、外部目录变化退出、空目录、接收时禁止打开，以及页面销毁不触发关闭回调；截图为 `asset_picker_selected.bmp`。
- 同一目标同时验证 GIF 左右换动画、跨页面保留索引、进入删除模式暂停/退出恢复、删后显示相邻动画、切屏期间拒绝打开删除面板，以及动画解码缓冲直到旧 screen 真正删除才释放。素材与解码器是桌面测试桩，不验证实际 EEGF 解码性能。
- `assets_service_tests` 编译生产素材服务函数体，检查目录快照、连续删除导致下标变化后仍删除正确素材、身份不匹配拒删、失败不广播、接收期间拒绝删改、删除与传输提交持锁及空目录。这是确定性的锁/调用顺序验证，不代替真实 RTOS 并发压力测试。
- CMake 从生产 `ble_ota.c` 抽取停止协调实现，替代射频 API，使用真实 host 测试线程执行事件与完成回调。覆盖100轮启停、5秒等待超时后继续同一请求、回调返回前不释放资源、host 内同步停止拒绝，以及 OTA 上层清理重试；停止成功后才 abort/free，重复停止幂等。它验证任务与资源生命周期，不替代设备上的 NimBLE/RF 并发验收。
- `settings_tests` 编译完整生产 `svc_settings.c` 的函数体（仅移除平台 include，由测试替代 NVS/RTOS/BSP API）：验证四种语言冷启动重读、缺失/非法值、open/set/commit 失败、重复值不写盘、未初始化拒绝、恢复 100/50/en 默认值及旧防抖回调不覆盖默认值；默认值保存后的亮度硬件错误不改变持久化成功结果。假 NVS 不模拟真实掉电、垃圾回收或多任务并发，仍需板上重启验收。

- 锁定 / 解锁提示在白底上使用 56 px 半透明灰圆，包含 `e616` / `e617`，图标 `y=26`；解锁提示仍显示时即可下拉，快速锁 / 解锁 / 再锁不会被旧动画清掉。白底截图为 `home_locked.bmp`、`home_unlocked.bmp`。

- 充电事件回调不得直接导航：复制 payload 后再由生产轮询函数消费；覆盖连续状态合并、事件参数生命周期、30 轮在 0/10/100/240/300 ms 拔线、切屏结束后返回 Home 和返回栈清理。主机测试不模拟 ESP 任务栈容量，也不验证实际电源切换。

不覆盖：BLE 栈/Flash 实际写入与真实并发时序、触摸控制器抖动、硬件刷新性能、ESP 堆与断电恢复。屏幕截图为 466×466 方形 framebuffer；实际硬件的圆形可视边界需上板确认。

- TinyRT 应用从充电页或 Home 启动时，即使已有 15 秒空闲也不会被自动充电页抢占；额外 30 秒轮询保持会话。充电插拔事件保持同一 session、画布 CRC 和输入能力；实际触摸后新帧改变 CRC，正常 BACK 仅停止一次。覆盖启动请求已分配 session 但仍为 READY、STARTING 和 Home→Apps 切屏期间的事件，以及 READY 空闲、启动失败/停止后解除保护、大厅正常充电与拔线返回。运行应用插线的旧“停止并返回列表”预期已改为不中断应用。测试执行生产 `ui.c`、页面与 LVGL，TinyRT 服务为受控主机桩；生成的事件实现有显式编译依赖。
- 应用大厅的删除测试使用真实 pointer 和生产页面：确认中显示应用名称并提示同时删除存档，取消不调用服务；目录中的身份更新后拒绝旧确认，排队失败和后台失败均可重试。等待时禁止重复提交，忽略其他 `request_id` 的完成结果；16 项目录删除中间项后保留下一项，删除末项后保留前一项，空目录隐藏删除按钮。覆盖请求未完成时离页及再进入，并检查四语提示的显示范围。截图为 `apps_delete_{en,zh,ja,ko}.bmp`、`apps_delete_pending.bmp`、`apps_delete_failed.bmp`。服务为受控桩，真实清 KV 与停止运行目标由 TinyRT 服务测试覆盖。

## 实际 guest 帧预览

先依 [SDK 番茄钟测试说明](../../tinyrt-sdk/tests/pomodoro/README.md) 运行真实 WAMR，向已有目录导出 `ready.bin`、`running.bin`、`break.bin`、`restored.bin`。随后从 `esp32` 目录运行已构建的 UI 测试：

```powershell
$env:TINYRT_PREVIEW_FRAMES = 'C:/path/to/frames'
& ./build/ui_tests/ui_tests.exe
Remove-Item Env:TINYRT_PREVIEW_FRAMES
```

UI 测试读取四份实际 guest 帧，交给生产绘制器、字体和宿主返回按钮，生成同目录的四张 BMP，并应用 466×466 圆形可视遮罩。这条路径不在 UI 测试进程内执行 Wasm，也不是设备实拍。帧文件是本轮匹配 core 的 14340 B little-endian C 结构测试夹具，不能跨版本当作稳定文件或传输格式。PNG 结果及来源说明见 [番茄钟示例](../../tinyrt-sdk/examples/pomodoro/README.md)。

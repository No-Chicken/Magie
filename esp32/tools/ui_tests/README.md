# LVGL UI 主机回归

仅编译本地 x64 程序，不连接串口、不启动 BLE、不写设备。使用真实 LVGL、页面管理器、KEY 分发、Home/Panel、GIF、充电/关机页、素材删除面板、Sheet、Menu Host/Root/View 和字体；`shims` 替代 ESP 类型/日志，服务桩替代 BLE 快照及桌面不存在的素材分区/PMIC/亮度音量硬件。断言失败返回非零，截图输出到 `build/ui_tests/*.bmp`。

## 运行

先在已激活的 ESP-IDF 环境通过 main 原生 `idf.py build` 准备依赖，再从 esp32 目录执行（需 CMake、Python 和 MSVC；脚本自动定位 MSVC 并生成翻译表）：

```powershell
cmd /c tools\ui_tests\run.cmd
powershell -NoProfile -ExecutionPolicy Bypass -File tools/ui_tests/render_transfer_previews.ps1
```

`run.cmd` 通过 vswhere 定位带 C++ 工具的 Visual Studio，使用 x64 MSVC、PATH 中的 CMake 与 NMake。`build/ui_tests` 应使用同一 CMake 生成器；从其他生成器迁移时先将旧构建目录移出。测试配置与固件配置分离，固件不包含截图功能和测试桩。

预览脚本将本次测试产生的搜索、固件传输、失败 framebuffer 按原始像素拼成 `build/ui_tests/transfer_preview.png`，仅裁掉圆屏外区域；同时保存原尺寸 PNG 和资源传输 PNG。画面状态/百分比来自测试桩，非设备实传照片。

## 覆盖与边界

- `power_service_tests` 直接编译生产 `svc_power.c`，以 BSP 桩替代设备访问；检查电源默认参数、未装配设备、单项配置失败后继续应用其余项、返回首个错误、失败后重试、成功后幂等及配置失败时仍可读取电池状态。不验证实际充电电流或 PMIC 寄存器。
- `menu_service_tests` 直接编译三个菜单服务，替换单调时钟/随机源；验证番茄钟暂停继续、阶段轮次、时长边界和演示数据，不引入设备访问。
- `test_menu_features.c` 把黑白三页接进真实 LVGL/Sheet，验证计时、运行中进入编辑暂停、取消保留、零值禁用、离页继续；实际 pointer 拖动滚轮、Codex 横向翻页和圆点点击；三页及编辑器上滑返回 Launcher。三语言检查字体角色、动态文字字形及 Refresh/编辑按钮完整文案；八种无贴图天气场景及延迟销毁。截图为 `ported_<page>_<language>.bmp`，语言编号 0/1/2 对应 EN/ZH/JA。
- `test_font_pixels.c` 输出四字号全部字形的真实 LVGL 解码 A8 像素及度量到 `build/ui_tests/font_pixels.bin`。黑白迁移仍使用 main 未压缩字体；与 658f8a2 的 1,436 个共有字形逐像素、逐度量一致，并在四字号增加温度符号。新增/删除词条会改变总输出，不能把旧 hash 当作新词条的固定基准；主机像素一致不代替板上验收。

- 实际 pointer 点击/横拖驱动循环轮播，侧边一步、首尾归位、白球按压缩小与恢复、退出后取消中心延迟动作。
- 中心相邻两图标双向渐变，其他图标保持白色；中间态截图 `menu_gradient.bmp`。
- 生产 Home/Panel 蓝牙按钮打开统一接收 View；导航中断取消待打开请求。搜索、两类接收、失败及成功状态禁止下拉；取消停止通道和轮询并回 Menu，Menu 恢复下拉。
- 设置语言按钮与局部 Back，4 层嵌套与满栈拒绝；真实 pointer 从固定横线下拉返回 Home。
- 设置按钮先保存后切换、保存失败不切换；语言码到 UI 初始化映射；Menu 选到天气后跨 Sheet 收放、子页退出、Home 销毁重建仍停在天气。
- 持续按压时经过 HOME 坐标不清栈，最终返回 Home 才清栈。
- 搜索图标圆周运动、连接后停止、未知长度转为 0%、两类接收图标/进度、成功/失败图标及指定颜色。
- 连接提示立即显示“已连接”，图标先淡出再切换；快速状态合并到最新目标，进度/语言刷新不重播，旧 screen 退场期间图标动画已停止。通用淡出回调上下文隔离、取消不影响其它对象/位移、从当前透明度恢复。
- 取消按钮暗红；100% 接收不启动成功倒计时；两类成功点击立即执行及 5 秒自动执行且不重复，新传输/销毁撤销旧倒计时，真实 Home 语言通知保留秒数。成功截图为 `asset_success.bmp` 和 `firmware_success.bmp`。
- 搜索区域像素检查：无蓝色尾迹，仅保留放大镜运动；删除圆点不改变其他控件坐标。
- 历史状态隔离、两次轮询之间已经完成的短传输、固件/素材交替、重入以及 30 次创建/卸载/销毁。
- 全部翻译通过四个字号角色选择后均有实际字形，菜单/传输的十个 iconfont 码点无缺失。
- KEY 在 Home 逐层退出普通菜单；菜单里长按不锁定，纯 Home 长按建立触摸拦截层，触摸和短按保留锁定，再次长按解锁。接收页（含成功页）屏蔽三种 KEY，成功按钮和倒计时仍有效；锁定截图为 `home_locked.bmp`。
- `test_ui_events.c` 从生产 `ui.c` 在 CMake 配置时提取事件处理和轮询实现，使用真实 `app_bridge` 事件类型，验证快捷入口展开期间插线不会抢占 Home；等待、连接、固件/素材接收和失败期间插拔电源、三种 KEY、真实手势及 15 秒空闲都不能离页。停止服务失败后取消留页，成功取消后恢复充电导航。
- `test_system_pages.c` 验证关机文案在旋钮右侧居中，EN/ZH/JA 不重叠、英文完整单行；页面尚未成为 active screen 时，语言通知仍重译其自身控件，destroy 后通知无操作。截图为 `shutdown_en.bmp`、`shutdown_zh.bmp`。
- 真实 `lv_lib_pm` 深层历史 → 空闲充电 → KEY 短按返回 Home 并清栈；插线充电保留原页面历史。KEY 分发在全局切屏加载期间不导航，充电页长按/双击不动作；重复进入不覆盖最初进入原因，非充电页调用充电返回为空操作。
- `asset_picker_tests` 覆盖未选中禁删、左右浏览保留多选、按稳定素材身份删除、失败保留选择、外部目录变化退出、空目录、接收时禁止打开，以及页面销毁不触发关闭回调；截图为 `asset_picker_selected.bmp`。
- 同一目标同时验证 GIF 左右换动画、跨页面保留索引、进入删除模式暂停/退出恢复、删后显示相邻动画、切屏期间拒绝打开删除面板，以及动画解码缓冲直到旧 screen 真正删除才释放。素材与解码器是桌面测试桩，不验证实际 EEGF 解码性能。
- `assets_service_tests` 编译生产素材服务函数体，检查目录快照、连续删除导致下标变化后仍删除正确素材、身份不匹配拒删、失败不广播、接收期间拒绝删改、删除与传输提交持锁及空目录。这是确定性的锁/调用顺序验证，不代替真实 RTOS 并发压力测试。
- CMake 从生产 `ble_ota.c` 抽取 `ble_ota_stop()` 编译为独立测试，替代射频 API 并检查停止成功后才 abort/free、重复停止幂等、停止失败不释放仍可能在用的资源。这验证关闭函数的调用顺序，不模拟真实 NimBLE 调度。
- `settings_tests` 编译完整生产 `svc_settings.c` 的函数体（仅移除平台 include，由测试替代 NVS/RTOS/BSP API）：验证三种语言提交后模拟冷启动重读、缺失/非法存储值、open/set/commit 失败、重复设置不写盘、未初始化拒绝，以及不改亮度/音量。假 NVS 不模拟真实掉电、垃圾回收或多任务并发，仍需板上重启验收。

- 锁定 / 解锁提示在白底上使用 56 px 半透明灰圆，包含 `e616` / `e617`，图标 `y=26`；解锁提示仍显示时即可下拉，快速锁 / 解锁 / 再锁不会被旧动画清掉。白底截图为 `home_locked.bmp`、`home_unlocked.bmp`。

不覆盖：BLE 栈/Flash 实际写入与真实并发时序、触摸控制器抖动、硬件刷新性能、ESP 堆与断电恢复。屏幕截图为 466×466 方形 framebuffer；实际硬件的圆形可视边界需上板确认。


黑白迁移：test_menu_features 直接链接 main svc，验证三 App 中英日字体、Refresh 内容边界、隐藏冗余文案、真实指针滚轮/翻页/上滑返回、八种无贴图天气及退场生命周期。run.cmd 自动定位本机 MSVC，使用 CMake/NMake。

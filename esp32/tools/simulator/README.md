# EEBadge Windows 仿真器

Windows 工程位于 `C:\projects\program\lv_sim_win`，接入 LVGL 9.5.0。显示区域为直径 466 像素的圆屏：保留 466×466 页面坐标，圆外用暗灰色遮罩覆盖并屏蔽点击，边缘抗锯齿。窗口和截图采用相同边界，不修改固件页面。`EEBadge.props` **直接编译本仓库 `components/ui` 的生产源码、字体与翻译表**，没有需要来回同步的 UI 副本。

## 使用

```powershell
cd C:\projects\program\lv_sim_win
.\build-eebadge.ps1                 # 构建并打开交互窗口
.\build-eebadge.ps1 -NoRun          # 只构建
.\build-eebadge.ps1 -Capture        # 无窗口导航检查并截图，默认中文
.\build-eebadge.ps1 -Capture -Language en
.\build-eebadge.ps1 -Language zh -StartPage settings  # 直接打开设置交互窗口
.\build-eebadge.ps1 -Language ko -StartPage language
```

截图在 `Output\Screenshots\zh`（英文为 `en`）中，包含 `home`、`quick-panel`、`menu`、`settings`、`games`、`bluetooth-ota`、`gallery-gif-empty`，各有 BMP 和便于 AI/界面查看的 PNG。蓝牙连接后另有 `bluetooth-connected-1`、`-2`、`-3`、`-1-loop` 四张，检查后缀每 600 ms 按 1→2→3→1 个点循环，同时确认图标保持静止且不重新淡入淡出。`bluetooth-search-timeout` 展示搜索满 120 秒后的超时提示、红色失败图标与取消倒计时；`bluetooth-search-timeout-return` 展示再过 5 秒自动回到菜单。此流程还检查超时前页面仍在搜索、倒计时后 BLE 替身已停止且 busy 解除，菜单保持展开。

截图流程还分别生成 `ble-*` 与 `usb-*`：等待、15 帧放大镜运动（每帧 80 ms，覆盖完整周期）、4 帧连接点号（每帧 600 ms）、接收 0/37/100%、失败、成功、120 秒搜索超时和自动返回菜单，用于逐项对照两个通道的共用界面。另有 `charge-charging`、`charge-complete`、`shutdown`、`startup`；充电截图使用固定 80% 电量，`charge-complete` 仅注入停止充电状态。

全部为 LVGL 生成的 466×466 画面，再叠加与窗口相同的圆屏遮罩；不包含窗口边框、鼠标或系统缩放，不包含独立 top layer 上的性能浮层。无窗口检查模拟下拉快捷栏和上拉菜单，确认 Home 启动、菜单激活和接收页 busy 状态后截图，失败返回非零。

交互窗口用鼠标按住拖动模拟触摸，保留原始手势。`Esc` 模拟 KEY 单击、`D` 双击、`L` 长按；`F12` 将当前页面保存为工作目录的 `screenshot.bmp`。关机只退出当前仿真进程。

当前应用大厅默认使用简化界面（`CONFIG_TINYRT_HALL_SIMPLE=y`）：固定 210×210 的不透明图片，支持左右拖动与 180ms 位置吸附，点击中央应用卡片调用应用启动服务，滑动期间不触发启动，启动排队期间禁止重复请求。没有缩放、明暗或本地长按删除；卸载使用 BLE 管理命令和共用警告弹窗。轮播末尾固定显示“+ 添加应用”，中央添加卡可点击进入现有添加页；底部弧形条显示当前选中位置。顶部标题静态显示，Host 原有返回横杠仍由 Host 管理。完整大厅代码暂保留在关闭该配置的分支中，供原功能回归使用。

设置页及语言页横滑时显示贴边弹性凸起（左侧 ›、右侧 ‹）；拖动超过 64px 后松手，收回动画结束再返回上一级，拖回或距离不足则取消。按住顶部横杠向下拖返回 Home；设置列表上下滚动。语言选项为 English / 简体中文 / 日本語 / 한국어。恢复确认只将本进程的亮度、音量、语言复位，保留素材语义；无 NVS 或硬件写入。截图流程另外输出 `settings-pressed`、`settings-scrolled`、`language`、`factory-reset` 和 `language-pull-home`，并用实际 pointer 检查上述手势。

## 给另一任务中的 AI

1. 从本目录读取 `README.md` 和固件的 `AGENTS.md`、`components/ui/README.md`。
2. 直接编辑 `C:\projects\Git_Projects\EEBadge\esp32\components\ui` 的页面、公共组件或字体。不要在 Windows 工程里复制或重写页面。
3. 执行 `build-eebadge.ps1 -Capture`，查看目标页面截图，迭代修改。
4. 回到固件工程使用 `build_utf8.bat build` 与 `tools/ui_tests/run.cmd` 检查。桌面编译通过不等同于硬件已验证。

`EEBadge.props` 包含现有页面组的源列表。新增目录/页面时同时检查固件 `components/ui/CMakeLists.txt` 与此属性文件。`build-eebadge.ps1` 使用固件同一生成器从 `strings.csv` 更新 `common/lv_i18n.*`；生成结果不手改。修改 CJK 词条后必须按固件文档更新全部字号子集。

## 平台替身边界

- `simulator_stubs.c` 只替换 `svc_*`、`app_bridge` 和硬件接口，不替换页面。
- 应用页使用仅含 Flappy Bird 的目录服务替身，编译生产 `pages/apps/*.c` 与 `ui_menu_apps.c`，头来自 `esp32/tinyrt/runtime/include`。封面从当前示例素材生成；安装入口只改变本进程显示状态，没有 Wasm 执行、包安装或真实配对；真实 guest 截图与设备测试另行验证。
- 电池固定 80%、未充电；亮度/音量保存在本次进程内，语言可用参数选择。
- 素材目录为空，Home 是生产代码的纯色背景，GIF 页显示生产空素材占位。尚不导入本地图片或解码动画。
- BLE 与 USB 共用接收页，默认进入等待状态并可取消；连续等待 120 秒未连接时显示超时，再经过 5 秒自动返回上一页，交互窗口与无窗口截图使用相同逻辑。无窗口截图流程通过 `simulator_set_bluetooth_connected()` 注入连接状态，通过 `simulator_set_ota_status()` 注入接收进度和结果，之后重新进入接收页验证搜索超时流程。普通交互窗口仍默认搜索；这些输入只验证界面，没有实际 BLE 广播、USB 通信、传输、Flash、OTA 校验或设备重启。
- Windows 使用 32 位渲染缓冲；固件显示传输为 RGB565，实际屏幕颜色和性能需板上检查。

## 首次接入/移动仓库

```powershell
& C:\projects\Git_Projects\EEBadge\esp32\tools\simulator\install.ps1 -SimulatorRoot C:\projects\program\lv_sim_win
```

此操作给原 `.vcxproj` 增加一条 `EEBadge.props` 导入，启用缺少的字号和 `LV_USE_SNAPSHOT`，生成独立的 `build-eebadge.ps1`。用户原 `build.ps1` 和原 demo 入口文件保留；构建时排除 demo 入口并采用本目录 `simulator_main.cpp`。属性表设置 C11、UTF-8、Windows 宏隔离和对象内嵌调试信息，避免原构建缓存/PDB 服务造成跨环境失败。首次遇到旧缓存链接失败，可执行原 `build.ps1 -Rebuild -NoRun` 重建生成物。

要求已安装 Python、Pillow、Visual Studio C++ Build Tools，并保留原仿真工程的 LVGL 子模块及 NuGet 构建依赖。封面由 `tools/codegen/generate_simulator_cover.py` 从 `tinyrt-sdk/examples/flappy/cover.png` 自动生成到构建目录，不提交生成数组。若默认 Python 缺少 Pillow，可用 `EEBadgePython` 环境变量指定已安装 Pillow 的解释器。

### Windows 编译注意

`WIN32_LEAN_AND_MEAN` 用于避免 Winsock 的 `s_host` 宏污染生产菜单变量，但 LVGL 9.5 的 Windows 后端有源文件依赖 Windows 头间接声明 `malloc/free`。精简 Windows 头后必须显式 `/FI stdlib.h`：否则 C4013 会假定 `malloc` 返回 int，在 x64 下截断地址，实测 `lv_init → lv_thread_init + 0x51` 崩溃。属性表保留 `/we4013`（`TreatSpecificWarningsAsErrors`）防止复发；不需要改生产 UI 或第三方源文件。对象内嵌调试信息与关闭全程序优化用于避免本机旧 PDB/LTCG 缓存导致的 C1041、LNK1103；不影响固件构建选项。

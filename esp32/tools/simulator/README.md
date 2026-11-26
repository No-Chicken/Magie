# Magie Windows 仿真器

Windows 工程位于 `<仿真器工程根>`，接入 LVGL 9.5.0。显示区域为直径 466 像素的圆屏：保留 466×466 页面坐标，圆外用暗灰色遮罩覆盖并屏蔽点击，边缘抗锯齿。窗口和截图采用相同边界，不修改固件页面。`Magie.props` **直接编译本仓库 `components/ui` 的生产源码、字体与翻译表**，没有需要来回同步的 UI 副本。

## 使用

```powershell
Set-Location "<仿真器工程根>"
.\build-magie.ps1                 # 构建并打开交互窗口
.\build-magie.ps1 -NoRun          # 只构建
.\build-magie.ps1 -Capture        # 无窗口导航检查并截图，默认中文
.\build-magie.ps1 -Capture -Language en
.\build-magie.ps1 -Language zh -StartPage settings  # 直接打开设置交互窗口
.\build-magie.ps1 -Language ko -StartPage language
```

截图在 `Output\Screenshots\zh`（英文为 `en`）中，包含 `home`、`quick-panel`、`menu`、`settings`、`games`、`bluetooth-ota`、`gallery-gif-empty`，各有 BMP 和 PNG。`connected-waiting` 展示已连接但未发送状态，`receive-waiting` 验证等待超过 120 秒仍保持接收页。

截图流程还分别生成 `ble-*` 与 `usb-*`：等待、15 帧放大镜运动（每帧 80 ms，覆盖完整周期）、4 帧连接等待（每帧 600 ms）、接收 0/37/100%、失败、成功、长时间等待，用于逐项对照两个通道的共用界面。另有 `charge-charging`、`charge-complete`、`shutdown`、`startup`；充电截图使用固定 80% 电量，`charge-complete` 注入充满状态。

配对相关另外输出：设置 → 配对页的 `pair-unbound`、`pair-waiting`、`pair-code`、`pair-success`、`pair-bound`、`pair-confirm`、`pair-confirmed`；已配对未连接的固件等待页 `ble-waiting-bound`；应用接收页 `app-install-unbound`、`app-install-bound`、`app-install-connected`。中间态由 `simulator_set_pairing()` 注入。

全部为 LVGL 生成的 466×466 画面，再叠加与窗口相同的圆屏遮罩；不包含窗口边框、鼠标或系统缩放，不包含独立 top layer 上的性能浮层。无窗口检查模拟下拉快捷栏和上拉菜单，确认 Home 启动、菜单激活和接收页 busy 状态后截图，失败返回非零。

交互窗口用鼠标按住拖动模拟触摸，保留原始手势。`Esc` 模拟 KEY 单击、`D` 双击、`L` 长按；`F12` 将当前页面保存为工作目录的 `screenshot.bmp`。关机只退出当前仿真进程。

应用大厅只有一种实现（`components/ui/pages/menu/views/ui_menu_apps.c`）：固定 210×210 的不透明封面，左右拖动并以 180 ms 吸附，列表不循环（第一张左侧、末尾“+ 添加应用”右侧无邻居）。点击中央卡片启动应用，滑动期间不触发启动，启动排队期间禁止重复请求。选中应用时底部显示灰色“删除”按钮，确认弹窗后卸载；不支持长按删除。中央添加卡进入添加页；底部弧形条显示当前位置。顶部标题静态显示，返回横杠由 Host 管理。

设置页及语言页横滑时显示贴边弹性凸起（左侧 ›、右侧 ‹）；拖动超过 64px 后松手，收回动画结束再返回上一级，拖回或距离不足则取消。按住顶部横杠向下拖返回 Home；设置列表上下滚动。语言选项为 English / 简体中文 / 日本語 / 한국어。恢复确认只将本进程的亮度、音量、语言复位，保留素材语义；无 NVS 或硬件写入。截图流程另外输出 `settings-pressed`、`settings-scrolled`、`language`、`factory-reset` 和 `language-pull-home`，并用实际 pointer 检查上述手势。

使用仿真器可执行文件的 `--capture-dir <已有目录> --capture-boot` 参数，可按 100 ms 间隔录制开机动画，并检查最终进入 Home。

## 版本全景图

每次发布前用中文截图生成一张分组全景图，按版本放在 `esp32/assets/simulator/<VERSION>/overview-zh.png`，便于对比版本间的 UI 变化：

```powershell
.\build-magie.ps1 -Capture
python -X utf8 "<仓库>\esp32\tools\simulator\compose_overview.py" Output\Screenshots\zh "<仓库>\esp32\assets\simulator\<VERSION>\overview-zh.png" --title "Magie <VERSION> · 仿真全景 (zh)"
```

全景图排除放大镜动画逐帧图，连接等待画面保留首帧。标题和分组名称使用微软雅黑或 Noto Sans CJK。

## 修改页面

直接编辑 `esp32/components/ui`，不要在 Windows 工程里复制或重写页面；用 `build-magie.ps1 -Capture` 看截图迭代。桌面编译通过不等同于硬件已验证。

`Magie.props` 包含现有页面组的源列表。新增目录/页面时同时检查固件 `components/ui/CMakeLists.txt` 与此属性文件。`build-magie.ps1` 使用固件同一生成器从 `strings.csv` 更新 `common/lv_i18n.*`；生成结果不手改。修改 CJK 词条后必须按固件文档更新全部字号子集。

## 平台替身边界

- `simulator_stubs.c` 只替换 `svc_*`、`app_bridge` 和硬件接口，不替换页面。
- 应用页使用仅含 Puff 的目录服务替身，编译生产 `pages/apps/*.c` 与 `ui_menu_apps.c`，头来自 `esp32/tinyrt/runtime/include`。封面从当前示例素材生成；安装入口只改变本进程显示状态，没有 Wasm 执行、包安装或真实配对；真实 guest 截图与设备测试另行验证。
- 电池固定 80%、未充电；亮度/音量保存在本次进程内，语言可用参数选择。
- Home 展示素材目录里的静态壁纸，GIF 页显示生产空素材占位。
- BLE 与 USB 共用接收页，默认进入等待状态并可取消；等待不设超时，实际传输停滞才报错，交互窗口与无窗口截图使用相同逻辑。无窗口截图流程通过 `simulator_set_bluetooth_connected()` 注入连接状态，通过 `simulator_set_ota_status()` 注入接收进度和结果，之后重新进入接收页验证等待持续有效。普通交互窗口仍默认搜索；这些输入只验证界面，没有实际 BLE 广播、USB 通信、传输、Flash、OTA 校验或设备重启。
- Windows 使用 32 位渲染缓冲；固件显示传输为 RGB565，实际屏幕颜色和性能需板上检查。

## 首次接入/移动仓库

```powershell
& "<Magie 仓库根>\esp32\tools\simulator\install.ps1" -SimulatorRoot "<仿真器工程根>"
```

此操作给原 `.vcxproj` 增加一条 `Magie.props` 导入，启用字号、`LV_USE_FONT_COMPRESSED` 与 `LV_USE_SNAPSHOT`，生成独立的 `build-magie.ps1`。用户原 `build.ps1` 和原 demo 入口文件保留；构建时排除 demo 入口并采用本目录 `simulator_main.cpp`。属性表设置 C11、UTF-8、Windows 宏隔离和对象内嵌调试信息，避免原构建缓存/PDB 服务造成跨环境失败。首次遇到旧缓存链接失败，可执行原 `build.ps1 -Rebuild -NoRun` 重建生成物。

要求已安装 Python、Pillow、Visual Studio C++ Build Tools，并保留原仿真工程的 LVGL 子模块及 NuGet 构建依赖。封面和壁纸由 `tools/codegen/generate_simulator_cover.py` 从 `tinyrt-sdk/examples/puff/cover.png` 与 `assets/demo/demopic1.png` 自动生成到构建目录，不提交生成数组；素材目录只含这一张静态壁纸，不含 GIF。主机测试沿用 Flappy 封面。若默认 Python 缺少 Pillow，可用 `MagiePython` 环境变量指定已安装 Pillow 的解释器。

### Windows 编译注意

`WIN32_LEAN_AND_MEAN` 用于避免 Winsock 的 `s_host` 宏污染生产菜单变量，但 LVGL 9.5 的 Windows 后端有源文件依赖 Windows 头间接声明 `malloc/free`。精简 Windows 头后必须显式 `/FI stdlib.h`：否则 C4013 会假定 `malloc` 返回 int，在 x64 下截断地址，实测 `lv_init → lv_thread_init + 0x51` 崩溃。属性表保留 `/we4013`（`TreatSpecificWarningsAsErrors`）防止复发；不需要改生产 UI 或第三方源文件。对象内嵌调试信息与关闭全程序优化用于避免本机旧 PDB/LTCG 缓存导致的 C1041、LNK1103；不影响固件构建选项。

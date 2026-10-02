# EEBadge

吧唧固件、硬件适配和应用安装入口。TinyRT 应用以签名 `.trpkg` 包安装，通过受限 Wasm ABI 运行；设备校验完整包后原子提交，重启后保留安装记录。

当前固件与SDK版本为0.1.0，Guest ABI、包格式、存储布局和BLE schema均为1。这是使用公开开发钥的开发预览，不适合量产；旧内部包和目录布局不兼容，需重建应用包并按产品部署流程重新准备媒体。

默认使用带指令计量的解释器；ESP32-S3 开发配置可显式启用可信编译的 AOT 后端，保留内存、栈边界和循环终止检查。AOT 包绑定目标与运行库兼容 ID，打包和固件配置见 [开发交付说明](esp32/tools/TINYRT_DEVELOPER_RELEASE.md)。

## 使用与二次开发

- **安装与游玩**：使用与包目标匹配的开发固件，打开应用大厅“+”的BLE安装窗口，按 [SDK安装流程](esp32/tinyrt-sdk/README.md#用户安装别人分享的包) 扫描、输入设备PIN并安装别人分享的`.trpkg`。安装后核查完整身份和实际后端，再启动应用。固件和工具附件尚未对外发布，当前从源码或已验证本地产物准备。
- **开发与分享**：按 [SDK AGENTS.md](esp32/tinyrt-sdk/AGENTS.md) 创建游戏、构建Wasm、用真实WAMR导出桌面PNG，再运行`python tools/tinyrt.py pack my-game --aot --development-key --wamrc path/to/wamrc.exe`。分享的开发包使用`demo.`命名空间，接收者需要匹配开发固件。公开钥签名不证明作者身份。

## 仓库分工

| 仓库 / 路径 | 职责 |
|---|---|
| [EEBadge](https://github.com/No-Chicken/EEBadge) | ESP32-S3 固件、显示和输入、BLE、NVS、产品页面与手机安装入口 |
| [tinyrt](https://github.com/No-Chicken/tinyrt) / `esp32/tinyrt/` | 签名包、原子包库、应用生命周期、WAMR 运行、权威 ABI / 协议契约、主机回归 |
| [tinyrt-sdk](https://github.com/No-Chicken/tinyrt-sdk) / `esp32/tinyrt-sdk/` | 独立应用编译/打包工具、BLE 客户端、番茄钟、贪吃蛇、NES迷宫与资源型原创卷轴示例 |

两个子仓使用 Git submodule 固定提交。EEBadge 是产品集成仓；TinyRT 可以独立测试，SDK 的应用编译不依赖 ESP-IDF。SDK 的 `contracts/source.json` 固定核心提交及三份契约 SHA-256，生成的 `include/tinyrt.h` 不手工维护。

```powershell
git clone --branch codex/app-hall --recurse-submodules https://github.com/No-Chicken/EEBadge.git
cd EEBadge
# 已有克隆：git submodule update --init --recursive
python esp32/tinyrt/scripts/fetch_wamr.py
```

以上指引对应当前 `codex/app-hall` 开发分支；本轮尚未合入 `main`。两个子模块位于 `esp32/tinyrt` 和 `esp32/tinyrt-sdk`。已有克隆切换到该分支后执行 `git submodule sync --recursive` 和 `git submodule update --init --recursive`，按父仓固定提交取依赖。

WAMR 由核心锁文件固定版本，拉取到被忽略的 `esp32/tinyrt/third_party/wamr/`。不要在子模块内随意切换最新分支后提交父仓；先验证相应组合。

## 开发与提交

1. 在需要改动的子仓建立 `codex/<主题>` 分支。核心接口变化先修改 core 的契约和对应测试；ABI 不兼容变化需要新 ABI 版本。
2. 核心通过回归后先 commit/push。SDK 用 `python scripts/sync_contracts.py --core ../tinyrt --revision <核心提交>` 更新契约，并用同命令加 `--check` 核对来源。
3. SDK 的工具、示例和运行测试通过后 commit/push SDK。普通示例先与 SDK 同仓，成熟后可独立仓；禁止 SDK 反向成为 core 构建依赖。
4. EEBadge 固定已推送、可获取的两个子仓提交，运行产品回归和固件构建，再提交父仓。发布记录需要列出产品、core、SDK、WAMR 和 ESP-IDF 版本组合。
5. 从新克隆检查子模块和构建。`main` 保持可验证状态；跨仓变更按上述顺序合入，避免父仓引用仅存在本机的提交。

不提交私钥、设备备份、配对 PIN、工具链、本机配置和构建缓存。公开测试签名 key_id=1 只用于开发；生产信任集由产品配置提供，应用签名与固件 OTA 签名独立。

## 构建与验证

当前板级集成使用 ESP-IDF 6.1（本轮验证修订 `fff9895c82d744c7237be8847347bdd1b07c6643`）。Windows 使用绝对路径的 `build_utf8.bat` 激活本机 EIM 环境并保持 UTF-8。该脚本、它调用的 `build_helper.bat`、`sdkconfig` 和签名私钥均为本机配置，不随仓库发布；新机器先按 [板级构建说明](esp32/README.md) 准备对应 EIM profile 和构建入口。已有签名设备需要提供其对应固件签名配置。

```powershell
$project = (Get-Location).Path # 当前目录为 EEBadge
& "$project/esp32/build_utf8.bat" -C "$project/esp32" -DTINYRT_TRUSTED_PUBLIC_KEY=C:/path/to/app-public.sec1 -DTINYRT_TRUSTED_KEY_ID=100 build
# 公钥为65字节未压缩SEC1 P-256；须与应用包的签名key_id匹配。
# 自定义依赖位置时显式传入 TINYRT_ROOT 和 WAMR_SOURCE_DIR。
```

默认应用信任集为空；需要显式配置上述应用公钥，设备才能接受对应签名包。

此命令仅构建。烧录必须核对设备身份、分区范围、原始备份和对应签名；主机成功不代表实机验收。测试串口控制台由 `CONFIG_TINYRT_TEST_CONSOLE` 控制，默认关闭。

- 核心构建、独立 WAMR host runner：见 [TinyRT README](esp32/tinyrt/README.md)。完整 host suite 当前验证 Windows x64/MSVC。
- 应用创建、编译、签名和 BLE 安装：见 [SDK README](esp32/tinyrt-sdk/README.md)。C/Wasm 工具链已验证 Zig 0.13.0。
- 服务、存储和传输回归：见 [产品回归](esp32/tests/tinyrt/README.md)；真实 LVGL 测试见 [UI 回归](esp32/tools/ui_tests/README.md)。
- 微信小程序原型：见 [app/README.md](app/README.md)。PC 的实际 BLE 安装验证不能代替 Android 手机/微信验收。

## 当前应用和存储边界

番茄钟面向 466×466 圆屏：中央大号倒计时、剩余进度环、开始/暂停胶囊按钮和圆形重置按钮，顶部保留宿主返回键。前台工作 25 分钟 / 休息 5 分钟，阶段结束后暂停，等待用户开始下一阶段；另有明确标记的 25 秒 / 5 秒测试包。布局及生产 LVGL 主机截图见 [番茄钟示例](esp32/tinyrt-sdk/examples/pomodoro/README.md)。

正常退出时宿主调用可选 `tinyrt_stop()`，番茄钟结算最后一段毫秒差并保存，重新打开总是暂停；写入失败保留原已提交状态。运行期间每 60 秒保存检查点，故障或断电只能恢复最近检查点。旧应用未提供 stop 仍可运行，新圆屏应用需要使用 SDK 所固定、支持新绘制接口的核心版本。

当前游戏示例为 [NES Maze](esp32/tinyrt-sdk/examples/nes-maze/README.md)：Guest 内运行 6502/PPU 与原创 ROM，输出256×240 RGB565，支持按住方向、松开/取消停止及宿主返回。完整执行检查开启的 v4 AOT 在30分钟连续操作中测得面板传输完成中位数48.28 FPS，范围47.75–48.80；解释器基线约4 FPS。游戏产帧约59.83 FPS，不能当作可见刷新率；详见[实机记录](esp32/tools/TINYRT_VALIDATION_20261001.md#最终连续运行验收)。该历史验收使用旧内部包布局；当前格式1包需重建并做本轮安装验证，不能把旧包直接安装。性能数字只代表该ROM和当时已验证优化，不代表通用NES兼容性；尚无音频。新增资源型`examples/nes-player`供通用路径与原创横向卷轴ROM测试，只支持mapper0的NROM-128/256、8 KiB CHR-ROM，不支持trainer、NES2、four-screen和音频；当前设备体验仍需新一轮肉眼确认。原 [NES N1](esp32/tinyrt-sdk/examples/nes/README.md) 保留为早期CPU/PPU验证探针。

| 能力 | 当前实现 |
|---|---|
| 应用安装和更新 | 最多16个应用，单个完整签名包不超过2 MiB；4992 KiB包分区含8 KiB目录，原子更新需要额外连续暂存空间 |
| 执行内存 | runtime 计量上限2 MiB，包含保守预留的 AOT 原生映射；Guest线性内存另受清单约束，UI/BLE等系统内存不在此配额内 |
| 应用私有小状态 | 每应用 16 个 i32；按应用 ID 隔离，更新保留，卸载清理；一次成功调用的更改整体持久化 |
| 包内资源 | 格式1的签名resources段；`asset_read`仅在init/event只读当前包，每次最多4096字节 |
| 私有文件 FS | 尚未提供文件名、目录、字节文件读写、文件配额或通用文件管理器 |
| Flash `storage` 分区 | 现有 EEAS/EEGF 原始素材格式；不能按 SPIFFS/LittleFS 挂载或格式化 |

番茄钟使用KV；NES Maze的原创ROM仍链接进Wasm，新的`nes-player`从包资源读取原创ROM。`draw_rgb565_scaled`由Host做最近邻缩放，源图不超过256×240，目标完整落在画布内。KEY1支持opt-in事件6，供应用按住动作使用；长按保留Host返回。通用私有文件、文件配额和掉电语义仍需独立设计；当前KV不等同于文件系统。

产品已有“应用大厅”、左右选择、点击“+”开启限时 BLE 安装，以及本地删除入口。电脑模拟手机的安装、查询和卸载流程见 [应用大厅说明](esp32/tools/APPS_TESTING.md)。页面美术与布局可以独立迭代；手机实际互通和 Wi-Fi 尚未验收。

当前构建来源、主机测试、完整显示路径及硬件验收边界见 [验证记录](esp32/tools/TINYRT_VALIDATION_20261001.md)，其中旧实验按时间保留，当前实现以文末整改记录为准。

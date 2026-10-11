# TinyRT 开发套件与固件交付

> 2026-10-11 整理：`tinyrt_factory.py` 已从 tools/ 移除，需要时从 Git 历史取回。日常使用见 tools/README.md 的四个入口。


当前主线固件 0.0.6、SDK 0.0.5、TinyRT 0.0.4；应用 Bird v5、Wave v11，分别以 VERSION / app.json 为准。Guest ABI、section 包格式、store 和 BLE schema 均为 1。主线已合入 main，是否提供下载以各仓实际发布附件为准。

**工具边界**：下文 `tinyrt_factory.py` 是旧 S3 / DIO / 3 MiB 槽工厂镜像工具，代码仍严格校验该组合，不支持当前 S31 / QIO / 3.5 MiB 布局。不要对 S31 构建套用下面的合并命令，也不要放宽校验。S31 使用 [板级说明](../../docs/boards/s31-v2.md) 的目标构建和生成的 flash_args；初始化整机镜像须来自同一次构建并核对所有偏移。普通应用槽 `.bin` 可用于同目标、同布局、同签名配置的 OTA；不能从地址 0 直接烧录。

本工具生成 **ESP32-S3、16 MiB Flash 的开发套件镜像**；下文包含Wasm-only基础配置与AOT开发配置。基础配置信任公开示例应用签名公钥 `key_id=1`，仅允许 `demo.` 命名空间且 AOT 权限为 `none`；此密钥的签名能力公开，不能作为生产环境的发布者身份保证。`CONFIG_TINYRT_PERFORMANCE` 和 `CONFIG_TINYRT_TEST_CONSOLE` 均默认关闭，发布构建保持关闭。独立 `.trpkg` 应用通过正常配对与安装流程使用，整机镜像不预装应用。

## 开发者入口

从 [SDK AGENTS.md](../../tinyrt-sdk/AGENTS.md) 开始，用游戏模板创建应用、构建Wasm、按Guest虚拟时钟导出真实WAMR预览，再生成开发AOT：

```powershell
# 从SDK根目录运行；工具路径按本机替换。
python -m pip install -r requirements.txt
python tools/tinyrt.py new my-game --app-id demo.my-game --title "My game" --template game
python tools/tinyrt.py build my-game --cc path/to/zig.exe
python tools/tinyrt.py run my-game --runner path/to/tinyrt-run.exe --frames 0,330
python tools/tinyrt.py pack my-game --aot --development-key --wamrc path/to/wamrc.exe
python tools/tinyrt.py validate my-game/build/demo.my-game.trpkg --development-key
```

SDK固定自建ESP32-S3 wamrc的SHA-256、目标与bounds/stack/loop-poll安全检查；`--wamrc`也必须匹配pin。Windows x64编译器约36 MiB，桌面runner与编译器目前只有已核验本地产物和release staging，附件下载以实际发布记录为准。桌面runner使用真实解释器，默认遵循Guest时钟；桌面耗时不是设备FPS，字体也不保证一致。接收开发AOT的factory须采用本页“AOT开发镜像”中的DEVELOPMENT授权、demo.范围和显式开发钥开关。

## 交付文件

| 文件 | 含义 |
|---|---|
| `factory.bin` | 从地址 `0` 起的完整 16,777,216 字节镜像；含构建生成的 bootloader、分区表、初始 OTA 数据、`ota_0` 固件，其余字节为 `0xFF` |
| `manifest.json` | 整机与四个来源文件的 SHA-256、尺寸、偏移、固定分区、开发信任范围、Wasm/AOT 构建能力和配置摘要；不包含主机绝对路径、设备标识或私钥 |
| 单独的 `.trpkg` | SDK 生成并验证的应用包，保留应用 ID、版本与整包摘要，供官方或第三方目录匹配 |
| 构建目录的 `eebadge.bin` | 应用固件，可用于符合该固件要求的既有设备 OTA；它不是地址 `0` 的整机镜像，不能单独完成旧 9 MiB 素材分区的迁移 |

固定布局为 `storage=0x610000+0x500000`、`app_packages=0xB10000+0x4E0000`、`app_data=0xFF0000+0x10000`；两个 OTA 槽各 3 MiB。`nvs`、备用 OTA 槽、素材、应用包库和应用存档全部为空；初始 `otadata` 也必须是两个擦除扇区。

空素材使用整段 `0xFF`，不伪造 `EEAS count=0`。生产 `asset_store_open()` 把擦除状态视为没有素材，`app_main()` 继续启动并由页面显示占位内容。新包库及应用 NVS 由各自正常首次启动流程初始化。设备原存档不在交付镜像中；已有设备的保留数据流程见 [迁移指南](reports/TINYRT_MIGRATION.md)。

## 从独立构建生成

先初始化仓库的 TinyRT 与 SDK 子模块，准备工程要求的 ESP-IDF 6.1、板型配置、字体，以及工程现有固件签名配置。`build_utf8.bat` 调用本机 EIM 环境，不把本机环境脚本、签名私钥或工作配置纳入交付。以下命令从仓库根目录执行，创建新的本地构建目录；目录已存在时改用新的名称。

```powershell
$repo = (Resolve-Path .).Path
$build = Join-Path $repo 'tmp/tinyrt-devkit-build'
New-Item -ItemType Directory -Path $build -ErrorAction Stop | Out-Null
$configLines = Get-Content -LiteralPath "$repo/esp32/sdkconfig" |
    Where-Object { $_ -notmatch '^(CONFIG_TINYRT_(AOT|PERFORMANCE|TEST_CONSOLE)=|# CONFIG_TINYRT_(AOT|PERFORMANCE|TEST_CONSOLE) is not set$)' }
Set-Content -LiteralPath "$build/sdkconfig" -Encoding utf8 `
    -Value ($configLines + '# CONFIG_TINYRT_AOT is not set' + '# CONFIG_TINYRT_PERFORMANCE is not set' + '# CONFIG_TINYRT_TEST_CONSOLE is not set')
& "$repo/esp32/build_utf8.bat" -B "$build" `
    -D "SDKCONFIG=$build/sdkconfig" `
    -D "TINYRT_TRUSTED_PUBLIC_KEY=$repo/esp32/tinyrt/tests/package/development-public.sec1" `
    -D "TINYRT_TRUSTED_KEY_ID=1" -D "TINYRT_TRUSTED_APP_PREFIX=demo." `
    -D "TINYRT_ALLOW_DEVELOPMENT_KEY=ON" build
if ($LASTEXITCODE) { throw 'Firmware build failed' }
python "$repo/esp32/tools/tinyrt_factory.py" "$build/flasher_args.json" `
    --output-dir "$repo/tmp/tinyrt-devkit-release" --acknowledge-development-key
if ($LASTEXITCODE) { throw 'Factory image generation failed' }
```

`python` 使用 Python 3.10 或以上；工厂合并工具只用标准库，但需保留同目录的 `generate_tinyrt_trust.py` 和 `generate_tinyrt_profile.py`，不要单独复制它。固件应用签名沿用独立构建的配置，不由合并工具签名。合并后的字节与四个输入完全相同，不改写 Flash 头；源镜像必须已经配置为 ESP32-S3、DIO、80 MHz、16 MiB。

同一组输入会得到相同镜像与清单；完整固件重新编译可能因编译时间、签名或工具链而改变摘要，不能由此推断构建不可用。每次生成必须使用新的输出目录，避免覆盖已有交付物。

## 工具核验范围

`tinyrt_factory.py` 读取同一构建目录中的 `flasher_args.json`、`config/sdkconfig.json`、`CMakeCache.txt`、生成的公钥信任头、AOT profile 头和四个固定二进制。映射必须精确对应构建目录内的固定文件；额外 NVS、素材、备份映射以及逃出该目录的符号链接均拒绝。启用 AOT 时还会按 CMake 中的绝对路径重新读取公开的来源清单、release profile、编译器与补丁来复核摘要；不执行编译器，不读取签名私钥。

配置必须明确包含 `TINYRT_AOT` 布尔值，并关闭测试控制台和性能采样。Wasm 构建只接受唯一 PUBLIC key 1、`demo.` 范围、`NONE` AOT 授权与全零 profile；AOT 开发构建只接受同一公钥的 `DEVELOPMENT` 授权和经复核的开发 profile。完整生成头须逐字匹配当前生成器输出，额外 C 声明也会拒绝，不能只拼入几个正确字段绕过校验。

生成前检查八分区完整内容、分区 MD5、ESP 镜像段边界、校验和、追加 SHA-256、应用尺寸、擦除状态的初始 OTA 数据，以及开发公钥与 `demo.` 范围。兼容工程用于 OTA 的 Secure Boot v2 RSA 签名块，只检查块结构、内容摘要和 CRC；**这不是签名者身份认证**，清单明确记录 `firmware_signature_authenticated=false`。镜像不能用于启用了 Flash 加密或 eFuse Secure Boot 的其他配置。

工厂镜像不包含 `.pem` 私钥、设备备份、原设备配对信息、个人素材、NVS、存档或预装应用。其来源限于上述构建产物，清单仅记录配置摘要，不复制配置里的本机路径。工具没有串口、BLE、设备读写或熔丝操作，也不自动调用烧录工具。上板测试与恢复必须使用单独核实过的设备方案，不能把“本地生成成功”当作“设备验证通过”。

## 开发者拿到镜像后的操作

目标是 Waveshare ESP32-S3-Touch-AMOLED-1.75、16 MiB Flash / 8 MiB PSRAM。下列整机操作适用于全新开发板或已决定清空的测试板，会覆盖原来的全部固件、素材、配对和存档；已有数据先按迁移指南备份。此步骤不操作 eFuse。

```powershell
python -m pip install esptool bleak
python -m esptool --chip esp32s3 --port COM12 --baud 921600 write-flash 0x0 factory.bin
```

端口按实际设备替换。正常启动后，在设备进入“应用大厅”→ `+`；从仓库 `esp32` 目录发送独立游戏包，首次按终端提示输入屏上的六位配对码：

```powershell
python -X utf8 tools/cli/app.py tinyrt-sdk/examples/flappy/build/demo.sky-hop.trpkg
```

收到 `installed` 后大厅出现 Flappy Bird，点击封面进入；触摸游戏区域或短按 KEY1 起跳，碰撞后点击橙色 OK 重开，顶部返回或 KEY1 长按退出。重复传同一包显示 `already-installed`；删除后可再次安装。最高分正常退出后保留。构建和素材说明见 [当前示例](../../tinyrt-sdk/examples/flappy/README.md)。

手机开发者可复用相同 BLE GATT 协议；桌面管理命令如下，先在大厅点 `+` 并保持连接窗口，地址由 `--scan` 获取：

```powershell
python -X utf8 tools/cli/app.py --scan
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF storage
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF info --app-id demo.sky-hop
python -X utf8 tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall --app-id demo.sky-hop
```

本地也可以长按中央应用卡片，确认删除；应用和该应用 KV 一起删除。查询详情会返回完整身份及签名 key ID，官网/第三方应用目录据此匹配。生产平台需换用受控发布者密钥，并保留 APK 的首次安全配对与设备本地重新配对流程。

## 编译自己的应用包

SDK 的打包和验签是独立步骤；开发包必须使用 `demo.` 应用 ID 与明确的 `--development-key`。例如已有 SDK 示例：

```powershell
python esp32/tinyrt-sdk/tools/tinyrt.py pack esp32/tinyrt-sdk/examples/flappy `
    --wasm esp32/tinyrt-sdk/examples/flappy/build/demo.sky-hop.wasm `
    --output tmp/flappy.trpkg --key-id 1 --development-key
python esp32/tinyrt-sdk/tools/tinyrt.py validate tmp/flappy.trpkg --key-id 1 --development-key
Get-FileHash -Algorithm SHA256 tmp/flappy.trpkg
```

Wasm 的构建方式、运行预算及游戏兼容边界按各示例说明执行；`validate` 验证包封套与签名，不执行 Wasm。手机或电脑目录匹配应使用稳定应用 ID、版本和整包 SHA-256，不以显示名称判断是否为同一应用。目录接口与传输命令以对应版本的协议文档为准。

工具主机测试使用人工固件二进制与真实信任/profile 生成器，覆盖干净输出、相同输入的确定性、拒绝覆盖、旧分区、错误 MD5、异常镜像、错误开发信任、测试开关、AOT 来源变更、profile/授权不一致、额外/越界文件映射、非空初始 OTA 数据和签名块损坏：

```powershell
python -B -m unittest discover -s esp32/tools/tests -p test_tinyrt_factory.py -v
```

## 受信 AOT 编译与服务器签名

仓库提供本地发布流水线构件 [release_compile.py](../../tinyrt-sdk/tools/release_compile.py)；上传鉴权、应用审核、任务队列和生产私钥托管需由发布服务器接入，并未随这些脚本部署服务器。上传应用不能选择发布密钥、编译器、release profile 或安全选项，也不能提交外部 AOT 后自报“已安全编译”。

流程为：开发者构建 Wasm；发布方审查应用与 ABI/权限/内存策略；受控任务使用固定源码构建的 wamrc 生成目标 AOT；重新核对来源与产物后签名；网站按完整包身份提供下载。手机先查询设备 runtime profile，再选择该目标的包或 Wasm 回退。签名元数据是发布方声明，机器码加载、内存边界、取消与恢复仍由宿主检查。

以下命令从**仓库根目录**运行。先按 [固定工具链说明](../../tinyrt/tools/toolchain/README.md) 构建编译器，取得 `provenance.json`。release profile 由发布操作方批准，字段与 compat ID 算法见 [包规格](../../tinyrt/specs/package.md#可信编译入口)；它固定整份 provenance、完整编译器/runtime 补丁集、ABI revision 和签名公钥摘要。路径中的 `path/to/...` 需替换为已审查的实际文件，不在此生成生产密钥。

```powershell
$repo = (Resolve-Path .).Path
$zig = (Get-Command zig).Source # 未加入 PATH 时，改为本机 zig.exe 的完整路径。
python esp32/tinyrt-sdk/tools/tinyrt.py build esp32/tinyrt-sdk/examples/flappy --cc "$zig"
if ($LASTEXITCODE) { throw 'Wasm build failed' }
$toolchain = (Resolve-Path 'path/to/aot-toolchain').Path
$releaseProfile = (Resolve-Path 'path/to/approved-release-profile.json').Path
$signingKey = (Resolve-Path 'path/to/release-signing.pem').Path
$runtimePatches = @(
    '0001-exec-env-cancellation.patch', '0002-aot-dbus-writes.patch',
    '0003-aot-mapping-budget.patch', '0004-esp-idf-native-stack.patch'
)
$patchArgs = @()
foreach ($patch in $runtimePatches) {
    $patchArgs += @('--runtime-patch', "$repo/esp32/tinyrt/patches/wamr/$patch")
}
python esp32/tinyrt-sdk/tools/release_compile.py `
    --manifest esp32/tinyrt-sdk/examples/flappy/app.json `
    --wasm esp32/tinyrt-sdk/examples/flappy/build/demo.sky-hop.wasm `
    --source-lock esp32/tinyrt/tools/toolchain/source-lock.json `
    --provenance "$toolchain/provenance.json" --release-profile "$releaseProfile" `
    @patchArgs --key "$signingKey" --output tmp/flappy-s3.trpkg
if ($LASTEXITCODE) { throw 'AOT compile/sign failed' }
```

默认包包含来源 Wasm；`--without-wasm` 省略解释器回退。编译命令固定目标、bounds/stack checks 和 loop poll，签名前重新检查编译器、补丁、配置与输入摘要，并独立验签后原子写包。来源清单任何字节改变都需要重新审批其 pin；不应直接放宽哈希检查。通用`tinyrt.py pack`只封装Wasm/resources；`pack --aot --development-key`用固定SDK工具链自行生成开发AOT。两者都生成唯一格式1包，不接收上传者提供的AOT或自报安全参数。完整包不超过2 MiB。

正式发布使用 `development=false` 和受控私钥，固件相应公钥设 `aot_authority: "release"`。当前/上一把公钥可用不同 key_id 同时保留轮换窗口；移除旧钥会影响旧包重检。PUBLIC 演示私钥及其签名不能当作生产信任：测试 AOT 必须同时使用 `development=true`、固件 `development` 授权、`demo.` 范围和显式开发钥开关；生成器拒绝给公开演示公钥 `release` 权限。SDK 的 `validate` 输出 `aot_validation: not_performed`，不是原生执行安全验收。

## AOT 固件 profile 与构建变量

`CONFIG_TINYRT_AOT` 支持 ESP32-S3 / ESP32-S31 + PSRAM；S31 默认配置已开启 AOT 并要求匹配 AOT 包。S3 与 S31 的 provenance、release profile、编译器和包均按目标独立提供。固件会调用 [generate_tinyrt_profile.py](../codegen/generate_tinyrt_profile.py)，从与签名任务一致的来源生成 `tinyrt_aot_profile.h`；启动时还须通过实际平台与执行 guard 检查。关闭时生成全零 profile，无需 provenance。配置入口见 [svc CMake](../../components/svc/CMakeLists.txt)和[profile 接口说明](../../components/svc/TINYRT_PROFILE.md)。

| 配置 | 含义 |
|---|---|
| `SDKCONFIG` | 独立构建的配置文件；其中 `CONFIG_TINYRT_AOT=y` 才启用候选后端 |
| `TINYRT_AOT_PROVENANCE` | 编译器实际 `provenance.json` 的绝对路径 |
| `TINYRT_AOT_RELEASE_PROFILE` | 发布操作方批准的 release profile JSON 绝对路径；与签名任务一致 |
| `TINYRT_TRUST_MANIFEST` | 公钥及 app ID 范围清单；AOT 钥显式声明 `release` 或 `development` |
| `TINYRT_ALLOW_DEVELOPMENT_KEY` | 默认 OFF；仅在信任 PUBLIC 演示公钥的测试构建中设 ON |
| `TINYRT_ROOT` | 可选 core checkout 路径，默认 `esp32/tinyrt` |
| `WAMR_SOURCE_DIR` | 可选、干净且固定 commit 的 WAMR 源码路径；CMake 自动准备并验证四份 runtime 补丁 |

继续使用上面的 `$repo`、`$toolchain`、`$releaseProfile`，创建单独的 AOT 构建目录。下面使用正式信任清单；若是公开演示钥测试配置，按前述开发限制单独显式开启开发钥选项。

```powershell
$trustManifest = (Resolve-Path 'path/to/trust.json').Path
$aotBuild = Join-Path $repo 'tmp/tinyrt-aot-release-build'
New-Item -ItemType Directory -Path $aotBuild -ErrorAction Stop | Out-Null
$configLines = Get-Content -LiteralPath "$repo/esp32/sdkconfig" |
    Where-Object { $_ -notmatch '^(CONFIG_TINYRT_(AOT|PERFORMANCE|TEST_CONSOLE)=|# CONFIG_TINYRT_(AOT|PERFORMANCE|TEST_CONSOLE) is not set$)' }
Set-Content -LiteralPath "$aotBuild/sdkconfig" -Encoding utf8 `
    -Value ($configLines + 'CONFIG_TINYRT_AOT=y' + '# CONFIG_TINYRT_PERFORMANCE is not set' + '# CONFIG_TINYRT_TEST_CONSOLE is not set')
& "$repo/esp32/build_utf8.bat" -B "$aotBuild" `
    -D "SDKCONFIG=$aotBuild/sdkconfig" `
    -D "TINYRT_AOT_PROVENANCE=$toolchain/provenance.json" `
    -D "TINYRT_AOT_RELEASE_PROFILE=$releaseProfile" `
    -D "TINYRT_TRUST_MANIFEST=$trustManifest" `
    -D "TINYRT_TRUSTED_PUBLIC_KEY=" -D "TINYRT_ALLOW_DEVELOPMENT_KEY=OFF" build
if ($LASTEXITCODE) { throw 'AOT firmware build failed' }
```

该命令只构建固件；整机镜像交付另须满足 `tinyrt_factory.py` 的开发镜像约束。ESP32-S3 与 ESP32-S31 需要分别编译和验收 AOT；改变 CPU 标签不能让已有机器码跨目标复用。当前产品 CMake 固定 `xtensa/esp32s3`，S31 还需对应平台实现、来源锁、profile 与独立产物，不能把当前 S3 配置描述为已支持 S31。

### AOT 开发镜像

开发 factory 必须另建 PUBLIC 演示信任配置，不能使用上面的正式发布钥。批准的开发 release profile 须为 `development=true`、`signing_key_id=1`，`signing_key_sha256` 为公开演示 SEC1 公钥的 SHA-256，其余来源与补丁 pin 仍须完整匹配。开发信任清单示例（公钥路径相对于清单文件）：

```json
{"keys":[{"key_id":1,"public_key":"PUBLIC-development.sec1","app_id_prefix":"demo.","aot_authority":"development"}]}
```

`PUBLIC-development.sec1` 的内容来自 `esp32/tinyrt/tests/package/development-public.sec1`。沿用本节 `$repo`、`$toolchain`，从仓库根目录执行；`path/to/...` 改为已审查的实际文件：

```powershell
$devProfile = (Resolve-Path 'path/to/approved-development-profile.json').Path
$devTrust = (Resolve-Path 'path/to/development-trust.json').Path
$devBuild = Join-Path $repo 'tmp/tinyrt-aot-devkit-build'
New-Item -ItemType Directory -Path $devBuild -ErrorAction Stop | Out-Null
$configLines = Get-Content -LiteralPath "$repo/esp32/sdkconfig" |
    Where-Object { $_ -notmatch '^(CONFIG_TINYRT_(AOT|PERFORMANCE|TEST_CONSOLE)=|# CONFIG_TINYRT_(AOT|PERFORMANCE|TEST_CONSOLE) is not set$)' }
Set-Content -LiteralPath "$devBuild/sdkconfig" -Encoding utf8 `
    -Value ($configLines + 'CONFIG_TINYRT_AOT=y' + '# CONFIG_TINYRT_PERFORMANCE is not set' + '# CONFIG_TINYRT_TEST_CONSOLE is not set')
& "$repo/esp32/build_utf8.bat" -B "$devBuild" `
    -D "SDKCONFIG=$devBuild/sdkconfig" -D "TINYRT_ROOT=$repo/esp32/tinyrt" `
    -D "TINYRT_AOT_PROVENANCE=$toolchain/provenance.json" `
    -D "TINYRT_AOT_RELEASE_PROFILE=$devProfile" -D "TINYRT_TRUST_MANIFEST=$devTrust" `
    -D "TINYRT_TRUSTED_PUBLIC_KEY=" -D "TINYRT_ALLOW_DEVELOPMENT_KEY=ON" build
if ($LASTEXITCODE) { throw 'AOT developer firmware build failed' }
python "$repo/esp32/tools/tinyrt_factory.py" "$devBuild/flasher_args.json" `
    --output-dir "$repo/tmp/tinyrt-aot-devkit-release" --acknowledge-development-key
if ($LASTEXITCODE) { throw 'AOT developer factory generation failed' }
```

工厂工具复核 ESP32-S3、PSRAM、固定目标/安全选项、完整编译器/runtime 补丁集及生成 profile，拒绝 RELEASE 授权、错误签名者、缺失来源和任何摘要不匹配。`manifest.json` 的 `trust.aot_authority`、`runtime.package_formats/backends` 和 `runtime.aot` 记录构建能力、compat ID、选项/来源摘要；其中 AOT enabled 表示构建候选开启，实际激活仍依赖设备的平台和 guard 检查。清单不会认证固件签名者，也不代表已经进行设备或性能验收。

## 格式 1 手机协商

手机先查 HELLO cap64，再查询 `RUNTIME_INFO=0x1B` 的136字节 runtime profile；默认未启用 AOT 时 profile 字段全零。APP_INFO只使用70字节schema1请求（u16=1 + identity68）与248字节schema1回复，package_format固定1。旧68/164字节布局不再支持；RUNTIME_INFO的package_formats只报格式1位（1）。STORAGE92字节、PREPARE/info72、最终 QUERY 身份确认及2 MiB包上限保持。客户端应拒绝未知 schema/位、长度或身份矛盾；不能由“安装成功”推断实际使用 AOT。

带 Wasm 的授权包遇到后端未启用、目标或 compat 不匹配，可以回退；详情中 `selected_backend=1` 且 `fallback_reason!=0` 时显示“兼容模式，性能降低”。同目标原生校验失败不会静默回退。协议偏移与错误码见 [包规格](../../tinyrt/specs/package.md#ble-协商合同)，查询命令见 [应用验收说明](APPS_TESTING.md#格式-1--aot-安装与手机协商)。

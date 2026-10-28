# TinyRT 开发套件与固件交付

固件、SDK 与 TinyRT 版本分别以各仓 `VERSION` 为准，应用版本以各自 `app.json.version` 为准。Guest ABI、section 包格式、store 与 BLE schema 均为 1。

固件构建和部署按 [S3 板级说明](../../docs/boards/s3-v1.md)、[S31 板级说明](../../docs/boards/s31-v2.md) 和 [工具入口](../README.md) 执行。首次部署使用同一次目标构建生成的完整烧录参数；普通 OTA 使用匹配目标、分区和签名配置的应用槽 `.bin`，不能从地址 0 直接烧录。应用包安装见 [应用安装手册](APPS_TESTING.md)。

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

SDK固定自建ESP32-S3 wamrc的SHA-256、目标与bounds/stack/loop-poll安全检查；`--wamrc`也必须匹配pin。桌面runner使用真实解释器，默认遵循Guest时钟；桌面耗时不是设备FPS，字体也不保证一致。接收开发 AOT 的固件须使用 development 授权、demo. 范围和显式开发钥开关。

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
& "$repo/esp32/tools/dev/idf.cmd" -B "$aotBuild" `
    -D "SDKCONFIG=$aotBuild/sdkconfig" `
    -D "TINYRT_AOT_PROVENANCE=$toolchain/provenance.json" `
    -D "TINYRT_AOT_RELEASE_PROFILE=$releaseProfile" `
    -D "TINYRT_TRUST_MANIFEST=$trustManifest" `
    -D "TINYRT_TRUSTED_PUBLIC_KEY=" -D "TINYRT_ALLOW_DEVELOPMENT_KEY=OFF" build
if ($LASTEXITCODE) { throw 'AOT firmware build failed' }
```

ESP32-S3 与 ESP32-S31 需要分别编译和验收 AOT；编译器、profile 与应用包必须匹配目标。

### AOT 开发配置

开发固件必须另建 PUBLIC 演示信任配置，不能使用上面的正式发布钥。批准的开发 release profile 须为 `development=true`、`signing_key_id=1`，`signing_key_sha256` 为公开演示 SEC1 公钥的 SHA-256，其余来源与补丁 pin 仍须完整匹配。开发信任清单示例（公钥路径相对于清单文件）：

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
& "$repo/esp32/tools/dev/idf.cmd" -B "$devBuild" `
    -D "SDKCONFIG=$devBuild/sdkconfig" -D "TINYRT_ROOT=$repo/esp32/tinyrt" `
    -D "TINYRT_AOT_PROVENANCE=$toolchain/provenance.json" `
    -D "TINYRT_AOT_RELEASE_PROFILE=$devProfile" -D "TINYRT_TRUST_MANIFEST=$devTrust" `
    -D "TINYRT_TRUSTED_PUBLIC_KEY=" -D "TINYRT_ALLOW_DEVELOPMENT_KEY=ON" build
if ($LASTEXITCODE) { throw 'AOT developer firmware build failed' }
```

## 格式 1 手机协商

手机先查 HELLO cap64，再查询 `RUNTIME_INFO=0x1B` 的136字节 runtime profile；默认未启用 AOT 时 profile 字段全零。APP_INFO只使用70字节schema1请求（u16=1 + identity68）与248字节schema1回复，package_format固定1。旧68/164字节布局不再支持；RUNTIME_INFO的package_formats只报格式1位（1）。STORAGE92字节、PREPARE/info72、最终 QUERY 身份确认及2 MiB包上限保持。客户端应拒绝未知 schema/位、长度或身份矛盾；不能由“安装成功”推断实际使用 AOT。

带 Wasm 的授权包遇到后端未启用、目标或 compat 不匹配，可以回退；详情中 `selected_backend=1` 且 `fallback_reason!=0` 时显示“兼容模式，性能降低”。同目标原生校验失败不会静默回退。协议偏移与错误码见 [包规格](../../tinyrt/specs/package.md#ble-协商合同)，查询命令见 [应用验收说明](APPS_TESTING.md#格式-1--aot-安装与手机协商)。

## S31 社区签名配置

S31 默认使用 config/community/trust.json，仅信任 key_id=100 的社区公钥、空 app_id_prefix 与 release AOT 授权。公开开发章不在该信任表中，开发钥选项保持 OFF。空信任表、错钥、额外钥或错误授权会使构建失败；其他目标的通用配置示例不替代这项 S31 检查。受控 AOT release profile 应使用 development=false、signing_key_id=100 和仓库社区公钥摘要；编译来源和安全检查保持原规则。Core/SDK 配套 PR 合入后再更新子模块，旧开发包隔离后需用社区签名同 app ID 包原地重装，不先卸载。

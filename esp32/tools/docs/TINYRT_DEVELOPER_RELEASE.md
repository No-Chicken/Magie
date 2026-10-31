# TinyRT 开发套件与固件交付

固件、SDK 与 TinyRT 版本分别以各仓 `VERSION` 为准，应用版本以各自 `app.json.version` 为准。Guest ABI、section 包格式、store 与 BLE schema 均为 1。

固件构建和部署按 [S3 板级说明](../../docs/boards/s3-v1.md)、[S31 板级说明](../../docs/boards/s31-v2.md) 和 [工具入口](../README.md) 执行。首次部署使用同一次目标构建生成的完整烧录参数；普通 OTA 使用匹配目标、分区和签名配置的应用槽 `.bin`，不能从地址 0 直接烧录。应用包安装见 [应用安装手册](APPS_TESTING.md)。

## 开发者入口

从 [SDK AGENTS.md](../../tinyrt-sdk/AGENTS.md) 开始，用游戏模板创建应用、构建Wasm、按Guest虚拟时钟导出真实WAMR预览，再生成开发AOT：

```powershell
# 从SDK根目录运行；工具路径按本机替换。
python -m pip install -r requirements.txt
python tools/tinyrt.py new my-game --title "My game" --template game
python tools/tinyrt.py build my-game --cc path/to/zig.exe
python tools/tinyrt.py run my-game --runner path/to/tinyrt-run.exe --frames 0,330
python tools/tinyrt.py pack my-game
python tools/tinyrt.py validate my-game/build/my-game.trpkg
```

SDK固定wamrc的SHA-256、目标与bounds/stack/loop-poll安全检查；`--wamrc`也必须匹配pin。桌面runner使用真实解释器，默认遵循Guest时钟；桌面耗时不是设备FPS，字体也不保证一致。

## 编译自己的应用包

SDK 的打包和校验是独立步骤，不需要密钥，应用 ID 不限命名空间。例如已有 SDK 示例：

```powershell
python esp32/tinyrt-sdk/tools/tinyrt.py pack esp32/tinyrt-sdk/examples/flappy `
    --wasm esp32/tinyrt-sdk/examples/flappy/build/demo.sky-hop.wasm `
    --output tmp/flappy.trpkg --key-id 1
python esp32/tinyrt-sdk/tools/tinyrt.py validate tmp/flappy.trpkg --key-id 1
Get-FileHash -Algorithm SHA256 tmp/flappy.trpkg
```

Wasm 的构建方式、运行预算及游戏兼容边界按各示例说明执行；`validate` 验证包封套与签名，不执行 Wasm。手机或电脑目录匹配应使用稳定应用 ID、版本和整包 SHA-256，不以显示名称判断是否为同一应用。目录接口与传输命令以对应版本的协议文档为准。

## AOT 编译与上架

`pack` 和 `release` 用固定编译器从 Wasm 生成 AOT，开发者不需要密钥，也不接收上传者提供的 AOT。AOT 机器码不受设备沙箱约束，所以上架边界在网站：必须要求包内含 Wasm，并用 `python tools/tinyrt.py validate <包> --rebuild-aot` 确认 AOT 与重新编译的结果逐字节一致。

## AOT 固件 profile 与构建变量

`CONFIG_TINYRT_AOT` 支持 ESP32-S3 / ESP32-S31 + PSRAM；S31 默认配置已开启 AOT 并要求匹配 AOT 包。固件 profile 由 SDK pin 生成，无需构建参数，见 [profile 接口说明](../../components/svc/TINYRT_PROFILE.md)。启动时还须通过实际平台与执行 guard 检查。

| 配置 | 含义 |
|---|---|
| `SDKCONFIG` | 独立构建的配置文件；其中 `CONFIG_TINYRT_AOT=y` 才启用候选后端 |
| `TINYRT_ROOT` | 可选 core checkout 路径，默认 `esp32/tinyrt` |
| `WAMR_SOURCE_DIR` | 可选、干净且固定 commit 的 WAMR 源码路径；CMake 自动准备并验证四份 runtime 补丁 |

## 格式 1 手机协商

手机先查 HELLO cap64，再查询 `RUNTIME_INFO=0x1B` 的136字节 runtime profile；默认未启用 AOT 时 profile 字段全零。APP_INFO只使用70字节schema1请求（u16=1 + identity68）与248字节schema1回复，package_format固定1。旧68/164字节布局不再支持；RUNTIME_INFO的package_formats只报格式1位（1）。STORAGE92字节、PREPARE/info72、最终 QUERY 身份确认及2 MiB包上限保持。客户端应拒绝未知 schema/位、长度或身份矛盾；不能由“安装成功”推断实际使用 AOT。

带 Wasm 的授权包遇到后端未启用、目标或 compat 不匹配，可以回退；详情中 `selected_backend=1` 且 `fallback_reason!=0` 时显示“兼容模式，性能降低”。同目标原生校验失败不会静默回退。协议偏移与错误码见 [包规格](../../tinyrt/specs/package.md#ble-协商合同)，查询命令见 [应用验收说明](APPS_TESTING.md#格式-1--aot-安装与手机协商)。

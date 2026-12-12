# TinyRT AOT profile

[S31 默认配置](../../sdkconfig.defaults.esp32s31) 同时打开两个开关。`CONFIG_TINYRT_AOT` 在启用 PSRAM 的 S31 上编入 AOT 后端。`CONFIG_TINYRT_REQUIRE_AOT` 要求安装和启动时都能选中相匹配的 AOT 代码。升级固件后，如果旧包只能回退到 Wasm，大厅会提示「需要更新」。

## 如何判断应用能否运行

设备的 API Level 与 AOT 工具链兼容性需要分别核对。新增宿主接口时，`api_level` 可以提高，`compat_id` 仍可能相同。命令见[应用查询与卸载](../../tools/docs/APPS_TESTING.md#查询与卸载)。

| 查询 | 判断依据 |
|---|---|
| `GET_DEVICE_INFO` | 包的 ABI 与设备一致，最低 API Level 不超过设备的 `api_level`。 |
| `RUNTIME_INFO` | 设备已启用 AOT，目标架构、CPU、AOT 格式和完整 `compat_id` 与包匹配。`backends` 同时报告 Wasm 和 AOT 时，S31 的安装和启动策略仍要求 AOT。 |
| `APP_INFO` | 已安装包选中了哪个后端。S31 要求 `selected_backend=2`、`fallback_reason=0`。 |

BLE 管理请求需要先通过认证。USB 安装器通过 EEOT 的 `INFO` 读取设备信息，通过 `MANAGEMENT` 查询 `RUNTIME_INFO`。`APP_INFO` 使用 BLE 查询。字段布局见 [BLE 协议](../ble_ota/BLE_PROTOCOL.md) 和 [TinyRT 包规格](../../tinyrt/specs/package.md#ble-协商合同)。

## 从构建到启动

[CMake](CMakeLists.txt) 调用 [generate_tinyrt_profile.py](../../tools/codegen/generate_tinyrt_profile.py) 生成候选配置。生成器读取 [SDK 工具链配置](../../tinyrt-sdk/tools/toolchains/esp32s31.json)、[源码锁定文件](../../tinyrt/tools/toolchain/source-lock-esp32s31.json) 和实际的编译器、运行时补丁，核对提交、补丁摘要和固定编译选项，再重新计算 `compat_id`。有任何不一致就终止构建。关闭 AOT 时，候选配置全零。

[应用服务初始化](apps/svc_apps_init.c) 时，`svc_apps_worker_bootstrap()` 先初始化运行时和执行超时保护，再调用 `svc_apps_runtime_profile_configure()` 确认后端可用，最后打开应用管理器。包校验、AOT 运行和 `RUNTIME_INFO` 都使用 `svc_apps_runtime_profile_get()` 返回的同一份配置。

升级 WAMR 或补丁时需要同步更新 SDK 工具链配置和编译器。来源摘要只能核对输入，发布平台还需重新编译并比对机器码。

## 崩溃位置

在设备「应用大厅 → 添加」打开接收窗口，从 `esp32/` 运行 `python -X utf8 tinyrt-sdk/tools/tinyrt.py info`。命令通过 USB 或已配对的 BLE 读取 `LAST_CRASH`（0x1F）。[应用管理器](../../tinyrt/runtime/manager/tinyrt_manager.c) 在内存中记录最近一次返回 `TINYRT_VERIFY_FAILED` 的回调，包含包身份、阶段和原因。重启后记录丢失，无记录时回复 `TINYRT_NOT_FOUND`。

函数索引和 PC 均为小端 u32，PC 表示出错函数内的 Wasm 字节偏移，0 是有效值。当前 S31 配置未启用 WAMR 调用栈转储，宿主在回调退出后只能读取原因。设备本机地址也无法直接换算成 Wasm 偏移，因此这两个字段均填 `0xffffffff`，SDK 显示「未知」。

## 构建变量

| 配置 | 含义 |
|---|---|
| `SDKCONFIG` | 独立构建的配置文件；其中 `CONFIG_TINYRT_AOT=y` 才启用候选后端 |
| `TINYRT_ROOT` | 可选 core checkout 路径，默认 `esp32/tinyrt` |
| `WAMR_SOURCE_DIR` | 可选、干净且固定 commit 的 WAMR 源码路径；CMake 自动准备并验证 runtime 补丁 |

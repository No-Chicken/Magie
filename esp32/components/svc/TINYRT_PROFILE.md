# TinyRT AOT profile

`CONFIG_TINYRT_AOT` 支持 ESP32-S3 / ESP32-S31 + PSRAM，S31 默认开启并要求匹配的 AOT 包。未启用 AOT 时，固件 profile 全零。启用时 CMake 自动调用 [generate_tinyrt_profile.py](../../tools/codegen/generate_tinyrt_profile.py)，输入是 SDK 的 `tinyrt-sdk/tools/toolchains/<target>.json`、core 的 source-lock 和 `tinyrt/patches/wamr` 下的 runtime 补丁，不需要任何构建参数。

生成器重新计算 compat_id，并把 source-lock、编译器补丁集、runtime 补丁集、固定编译选项与 SDK pin 逐项比对，任何一项不一致就让构建失败。只比对 pin 自身没有意义：compat_id 由 pin 里的摘要算出，改了 WAMR 补丁却没更新 pin 时只有读实际文件才能发现。升级 WAMR 或补丁时，SDK pin 与编译器必须一起更新。

候选头不能直接宣称后端已经启用；owner 在初始化实际平台映射、预算保护及执行 guard 后、`manager_open` 前调用 `svc_apps_runtime_profile_configure()`。

`svc_apps_runtime_profile_get()` 返回服务持有的常驻只读副本；将 `&get()->package` 同时用于 package verifier 与 AOT runtime config，RUNTIME_INFO 从这同一对象编码，避免宣称与实际选择不一致的 profile。机器码安全依赖 SDK 固定编译器和发布平台的复编译比对，来源摘要本身不是安全证明。

APP_INFO、RUNTIME_INFO 和 cap64 的字段定义以 [包规格](../../tinyrt/specs/package.md) 为准。管理访问仍先验证 BLE 认证；RUNTIME_INFO 是传输期间可读操作，回复 status+payload 总长受 256 字节上限约束。

## 构建变量

| 配置 | 含义 |
|---|---|
| `SDKCONFIG` | 独立构建的配置文件；其中 `CONFIG_TINYRT_AOT=y` 才启用候选后端 |
| `TINYRT_ROOT` | 可选 core checkout 路径，默认 `esp32/tinyrt` |
| `WAMR_SOURCE_DIR` | 可选、干净且固定 commit 的 WAMR 源码路径；CMake 自动准备并验证 runtime 补丁 |

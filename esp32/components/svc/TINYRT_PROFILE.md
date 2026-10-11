# TinyRT AOT profile 与公钥授权

未启用 AOT 时，固件 profile 全零；S31 默认配置已启用并要求匹配 AOT，需提供独立 RISC-V 来源与发布 profile。下方示例为 S3 的 Xtensa 目标，S31 使用 `--target-arch riscv32 --target-cpu generic-rv32` 与对应固定工具链。`svc_apps_runtime_profile_configure(NULL, false, false)` 明确恢复此状态；RUNTIME_INFO 仅报告 Wasm 后端。生成头也默认关闭，不需要编译器清单：

```powershell
python tools/codegen/generate_tinyrt_profile.py --output path/to/tinyrt_aot_profile.h
```

启用候选配置时，显式提供发布操作方控制的 source-lock、provenance、release-profile、按序 runtime 补丁和当前构建目标。生成器重新核查文件摘要、完整补丁集合、编译器二进制、来源提交、runtime ABI1、AOT格式5及九个固定选项；输出 `tinyrt_aot_profile_candidate`，兼容 ID 与 SDK `release_compile.py` 采用相同规范 JSON 算法。

```powershell
python tools/codegen/generate_tinyrt_profile.py --enable-aot --source-lock path/to/source-lock.json --provenance path/to/provenance.json --release-profile path/to/release-profile.json --runtime-patch path/to/0001.patch --runtime-patch path/to/0002.patch --target-arch xtensa --target-cpu esp32s3 --output path/to/tinyrt_aot_profile.h --dependency-list path/to/profile-inputs.txt
```

每份补丁按真实顺序重复 `--runtime-patch`。生成器只读取公开来源与哈希，不读取私钥，不依赖 SDK。候选头不能直接宣称后端已经启用；owner 在初始化实际平台映射/预算保护及执行 guard 后、`manager_open` 前调用 `svc_apps_runtime_profile_configure(&tinyrt_aot_profile_candidate, backend_ready, guard_ready)`。任何字段或门禁失败返回 INVALID_ARGUMENT，并把 active profile 归零。不要在 manager 使用其指针期间再次配置。

`svc_apps_runtime_profile_get()` 返回服务持有的常驻只读副本；将 `&get()->package` 同时用于 package verifier 与 AOT runtime config，RUNTIME_INFO 从这同一对象编码，避免宣称与实际选择不一致的 profile。机器码安全依赖可信编译与实际 runtime 检查，来源摘要本身不是安全证明。

公钥信任清单每项新增可选 `aot_authority`：`none`（省略时默认）、`release`、`development`。旧 `--public-key` 路径保持 `none`。轮换时用不同 key_id 同时保留当前与上一把公钥，分别显式设 `release`；移除旧记录会让旧包重检失败。`development` 的 app_id_prefix 必须限定 `demo.` 或其后代，运行 profile 也必须允许 development。公开 scalar1 测试公钥即使打开 `--allow-development-key` 也绝不允许 `release`。

APP_INFO schema2、RUNTIME_INFO 和 cap64 的字段定义以 [包规格](../../tinyrt/specs/package.md) 为准。管理访问仍先验证 BLE 认证；RUNTIME_INFO 是传输期间可读操作，回复 status+payload 总长受原 256 字节上限约束。

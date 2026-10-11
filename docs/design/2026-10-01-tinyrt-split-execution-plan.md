# TinyRT Split and Demo Implementation Plan

**Goal:** 建立可独立构建的 TinyRT 和 SDK 仓库，完成番茄钟及 NES N1 验证，测试和审查后提交、推送，EEBadge 固定子模块版本。

**Architecture:** TinyRT 持有运行时与权威契约，SDK 持有工具和示例，EEBadge 保留硬件和产品适配。先保全工作区，再并行实施不共享文件的 SDK/Pomodoro、NES 和 core 构建整理；主执行者负责集成、硬件验收和发布。

**Tech Stack:** C11, Python, WAMR 2.4.5 pinned commit, Zig 0.13.0, ESP-IDF 6.1, CMake, Git submodule.

**Spec:** [仓库与示例设计](2026-10-01-tinyrt-repositories-and-demo-validation.md)。用户已于本轮明确授权开始执行、创建仓库、测试后 commit/push，UI 改版后置。

## Global Constraints

- 保留当前已通过硬件验收的工作区和恢复材料；不改 bootloader、分区表、eFuse 或固件密钥。
- TinyRT 不依赖 EEBadge 或 SDK；固件构建不依赖 SDK；SDK 编译和打包不依赖 ESP-IDF。
- ABI 1 保持兼容。NES N1 为真实 CPU/PPU 计算试验；像素/按键扩展以测得性能为前提。
- 现有限制：包 ≤296 KiB、线性内存 ≤1 MiB、每回调预算 ≤100000；不可用无限循环耗尽预算代替主动分片。
- 番茄钟前台计时，25m/5m，阶段切换后暂停；运行检查点 60s；重启/重新打开暂停。
- UI 待办：游戏改应用，封面左右滑，+ 开蓝牙安装。不在本轮修改菜单和交互样式。
- 明确说明 FS 的已实现范围与缺口，不把 raw 包库或 KV 声称为通用文件系统。
- 私钥、设备备份、本机绝对依赖路径不推送。新仓库可见性待偏好确认，缺省私有。

## Review Focus

1. 未跟踪源码遗漏：迁移前保存工作区快照并逐项比对迁移清单。
2. 新克隆依赖旧目录：核心/SDK独立构建，子仓引用可从远端获取，路径配置测试覆盖。
3. 计时/存档异常：不规则时钟、uint32回绕、重建实例和持久写次数测试。
4. NES伪验证：与独立已知ROM预期核对状态和帧，区分正确性/模拟速度/显示速度。
5. 敏感材料误发布：按明确文件列表提交，检查 diff、密钥标记、产物和机器路径。

## Tasks

### Task 1: Preserve baseline and establish repository boundaries

- [ ] 保存 tracked diff、未跟踪源码及 SHA-256 清单；记录原 HEAD。
- [ ] 在现有工作区建 SDK 目标目录；保留旧源码直到迁移验证结束。
- [ ] 核心构建显式接收 WAMR_ROOT_DIR，去掉本机路径；公开契约归于 TinyRT。
- [ ] 将依赖 esp32/app 的测试迁回产品；可移植测试保留在 TinyRT 并使用独立夹具。
- [ ] 核心独立构建、SDK独立构建、产品固件构建通过。

### Task 2: SDK and Pomodoro

Files: `tinyrt-sdk/include/tinyrt.h`, `tools/tinyrt.py`, `tools/package.py`, `examples/pomodoro/`, `tests/`.

- [ ] 先写 manifest/build 与番茄钟行为测试并确认缺失功能导致失败。
- [ ] CLI 提供 build/pack；复用现有编译与签名逻辑，拒绝非法manifest。
- [ ] 实现前台番茄钟，开始/暂停/重置、阶段切换、受限检查点。
- [ ] native可控时钟单元测试 + 同配置真实WAMR运行测试通过。
- [ ] 生成正式25m/5m及明确标记25s/5s验证包。

### Task 3: NES N1

Files: `tinyrt-sdk/examples/nes/`, `tinyrt-sdk/third_party/nes/`, `tinyrt-sdk/tests/nes/`.

- [ ] 固定第三方来源/commit/许可证；构造可重建、自有NROM ROM，写预期状态验证。
- [ ] 将核心循环改成保留状态的有界step；guest内 freestanding 支持，无WASI。
- [ ] 先验证失败，再运行真实CPU/PPU并比对帧/状态；固定输入能改变结果。
- [ ] 编译Wasm，验证包大小、受限WAMR预算和峰值内存；记录成本。
- [ ] 若预算/性能不可接受，保留可重复实验与实际失败结论，不声称可玩。

### Task 4: Product integration and hardware trial

- [ ] 修正产品指向 core/SDK 的明确路径，更新协议导入和集成夹具路径。
- [ ] 核对 FS 历史需求，记录包库/KV/资源/私有文件能力差距；实现范围依实测需求裁定。
- [ ] 运行旧核心回归、产品服务/传输/UI测试和完整固件build。
- [ ] 识别设备与原始备份，再在明确授权范围内进行可恢复BLE试验，保存结果并恢复。
- [ ] 实机未执行项明确标记，不用主机测试代替。

### Task 5: Review, commit and push

- [ ] 对核心/SDK及产品集成作独立审查，修复重要问题并验证。
- [ ] 创建两个远端及本地Git仓库，提交通过测试的源码；先push子仓。
- [ ] EEBadge使用实际URL和可获取commit创建submodule引用，提交并push codex分支。
- [ ] 新克隆检查、仓库状态和远端commit核对；记录验收及FS/UI待办。

Execution ledger: `tmp/tinyrt-split-20261001/progress.md` in the primary EEBadge workspace. 不删除硬件恢复材料或本次证据。

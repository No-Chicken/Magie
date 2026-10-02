# 2026-09-29 至 30 日运行时实验记录

最新结论：**电脑端和 ESP32-S3 真机的基础解释器实验均通过，原产品应用已恢复**。
尚未实现外部应用的持久安装，不能据此宣称“一键安装”已完成。

## 2026-09-30 真机结果

用户明确授权本次临时烧录、测试并恢复，同时替代本机技能的环境变量条件。
未设置或模拟 `CODEX_ALLOW_HARDWARE_WRITE`，未修改该技能。先重新读取设备元数据和完整
ota_1 槽，核对分区与有效 OTA 状态，再仅写 `0x310000` 的应用区域。

| 项目 | 实测结果 |
|---|---|
| 设备 | COM12，ESP32-S3 rev0.2，16 MiB Flash、8 MiB PSRAM |
| 配置 | WAMR 2.4.5 classic interpreter，100,000 条指令预算，MEMPROT=1 |
| 行为 | hello、invalid_module、oob、grow_huge、spin_pure、spin_calls 全部通过 |
| 线性内存 | hello 同时验证初始页全零、扩容后旧数据保留和新增页清零 |
| 生命周期 | 50 次加载、执行、退出通过；跟踪分配 20→20 字节，runtime_destroy 后字节数/次数均为 0 |
| 跟踪峰值 | 207,806 字节，包含扩容时新旧线性内存同时存在；不是生产 UI/BLE 共存预算 |
| PSRAM 空闲 | 8,136,252→8,136,252 字节；最大块 7,995,392→7,995,392 |
| 内部堆 | 311,823→311,719 字节，减少 104；最大连续块均为 262,144 |
| worker 最小剩余栈 | 14,112 字节 |
| 堆完整性与日志 | 程序内堆检查通过；完整 25 秒日志由 check_log.py 验收 PASS |
| 耗时 | hello 8,964 µs；oob 1,506 µs；grow_huge 760 µs；pure 14,815 µs；calls 43,391 µs |
| 恢复 | 原 3 MiB 槽写回并由 esptool 校验；启动日志确认 eebadge 0.0.1 从 ota_1 启动，显示/触摸/IMU 初始化且 demopic1 素材仍可识别 |

上述耗时包括模块加载和销毁，不是纯解释执行性能。带宿主调用的循环触发了 20,000 次 host_add。
原固件与重新读取的备份 SHA-256 一致：`e022beccc3751e4452da4ad8f4eb69731110a993771c923c8fd3e5d6a3f6c8e0`。
没有目视验证屏幕；恢复结论来自写回校验和启动日志。

104 字节内部堆差异尚未精确归因。源码支持的候选是 WAMR 全局 runtime_lock 的首次
pthread mutex 初始化：它绕过自定义 allocator，且 runtime_destroy 不销毁该全局锁。
现有 50 次循环只重复 guest 生命周期，不能证明多次 runtime_init/destroy 后系统堆无持续下降。
后续用同一 worker 连续三轮完整初始化/销毁，以及父线程 create 前、join 后快照区分。

原始证据：[板端日志](results/2026-09-30-board.txt)、[烧录校验](results/2026-09-30-flash.txt)、
[恢复校验](results/2026-09-30-restore.txt)、[恢复启动](results/2026-09-30-restored-boot.txt)。
本次备份及操作日志在仓库根 `tmp/app-runtime-spike/20260930/`。
本轮没有运行 AOT，也没有验证通用异步取消或阻塞宿主调用可终止。

## 2026-09-29 电脑端结果

## 已执行的检查

| 项目 | 结果与证据 |
|---|---|
| Wasm 样例独立语义检查 | Node 9/9 通过；模块 180 字节 |
| 真实 WAMR host 执行 | Classic interpreter；6 个 case 全通过，50 次完整加载退出通过 |
| 线性内存契约 | 初始 64 KiB 全零；扩容到 128 KiB 后旧值保留、新页全零；均纳入 hello 的通过条件 |
| 异常 | 损坏 magic 拒绝、越界写 trap、超上限 grow 返回 -1 |
| 死循环 | pure 与 host-call 循环均收到 instruction-limit trap；后者调用 host_add 20,000 次 |
| 回收 | 50 次循环前后跟踪分配均为 32 字节；runtime_destroy 后字节数与分配次数均为 0 |
| 日志验收器 | 37/37 测试通过；真实 host 日志验收通过；覆盖缺失、重复、多轮拼接、错误平台、泄漏、assert/abort/堆损坏/WDT 等失败标记 |
| ESP32-S3 构建 | ESP-IDF 6.1，构建退出码 0；已用现有密钥签名；331,776 字节（324 KiB），3 MiB 槽余 89% |
| 配置 | MEMPROT 与锁开启；PSRAM 8 MiB/80 MHz；双 idle Task WDT 5 秒、panic 开启；WASI/AOT 关闭 |
| 设备只读检查 | esptool 确認 COM12 为 ESP32-S3 rev0.2、8 MiB PSRAM；完整读取 16,777,216 字节 Flash 并复位 |
| 分区 | 构建的 3,072 字节分区表与设备备份对应内容逐字节相同；当前有效槽 ota_1，0x310000、3 MiB |

原始 PROBE 输出摘录：[2026-09-29-host.txt](results/2026-09-29-host.txt)。
完整本机日志：`host/build/host-probe.log`。本机 host 为 MSVC x64 Debug 构建。
最新一次 pure/calls 整个 case 耗时分别为 483 / 1,489 微秒，包含加载和销毁，不能当作 ESP32 性能指标。

跟踪峰值 209,994 字节，包含测试的线性内存及扩容时旧、新内存短暂并存。
不含平台线程/锁、分配器头部、碎片或产品 UI/BLE；**不是最终 App 预算，也不是整个系统的峰值**。

## 本轮发现并修正的问题

1. Windows x64 不能套用通用 C native 桥；实际触发上游断言。改用官方 MASM 桥后通过。
2. IDF 6.1 的头文件不再间接声明 `struct stat`，且 picolibc 缺少 `renameat` 声明。
   仅在实验组件为两份上游文件补齐声明；未修改 WAMR 源码，未增加文件系统能力。
3. WAMR 默认线性内存走 `os_mmap`，初始 allocator 统计漏计。补充回归先检出失败，
   再启用 `ALLOC_WITH_USAGE` 并实现清零、扩容和跟踪，最终实际运行通过。
4. 日志门禁最初不接受 trap/heap 诊断，且仅检查 panic/Guru 会漏掉 assert/abort。
   已增加回归并修复，不以缺失记录或通过后崩溃的日志判定成功。

独立复核已检查生命周期、回调 ABI、清零、指令预算、配置漂移；发现项已处理。
产品源码和配置未修改，本次新增内容都在独立 spike 目录，尚未提交 Git。

## 本机产物与恢复证据

| 文件 | SHA-256 |
|---|---|
| `build/wasm_host_probe.bin` | `7da22220ca9b0c4aea8465ffb269896323ea3649fe3bee7591344460cf749bad` |
| `fixtures/probe.wasm` | `da2d948aff287a173bf61cda70fd8b61315012411354238eac69ac37eef10e08` |
| `tmp/app-runtime-spike/backups/com12-before-probe-20260929.bin`（仓库根下） | `ced742ee2546f6a8aa1a599cf0e538e3ba330c395bc8b5e28274d7a560d15279` |
| 同目录 `ota1-before-probe.bin` | `e022beccc3751e4452da4ad8f4eb69731110a993771c923c8fd3e5d6a3f6c8e0` |

设备备份中的 OTA 条目：`0xd000` 序号 7、`0xe000` 序号 8，状态均为 2（VALID），CRC 均有效。
只替换当前槽可保留启动选择和其它分区，但不能依赖自动回滚；须使用原槽备份恢复。
烧录、串口验收和恢复的完整命令见 [README.md](README.md#当前设备的手动烧录与恢复)。

## 尚未验证的后续范围

- 多轮完整运行时初始化后的系统堆变化；当前基础板端行为、堆检查和栈快照已补齐。
- 任意模块的加载时资源限制、异步取消、阻塞宿主调用或不可终止宿主函数。
- 生产 UI/BLE 共存时的内存预算、连续内存碎片和响应性。
- 外部包安装、版本兼容、权限、升级回退和卸载；目前模块仍嵌在固件中。
- AOT 性能、AOT 来源验证及安全边界。

9 月 29 日因缺少硬件写入授权仅做只读备份；9 月 30 日收到上述明确授权后完成临时烧录和恢复。

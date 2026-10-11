# WAMR 最小运行时实验

这是独立串口实验工程，目的是验证 ESP32-S3 上外部 App 运行时的基础行为。
不接入产品 UI、BLE 或素材分区，不提供 App 安装器。`probe.wasm` 目前嵌入测试固件，
因此本实验不能证明“不重刷系统即可安装 App”。实测结果见 [RESULTS.md](RESULTS.md)。

## 执行配置与验收

- WAMR 2.4.5，固定 commit `25bd7eb63e828e4bd242cc9b38d260b4b31c6605`，要求源码树干净。
- Classic interpreter；关闭 fast interpreter、AOT、JIT、WASI 和 guest 线程。
- 每次导出函数调用设置 100,000 条指令预算。它不限制宿主函数的阻塞时间，也不等同于异步取消。
- 使用各目标的官方 native 调用桥。Windows x64 用 MASM，ESP32-S3 用 Xtensa 汇编。
- 设备保留 MEMPROT、双 idle Task WDT（5 秒）与现有应用签名策略。
- `ALLOC_WITH_USAGE=1` 让运行时与线性内存经过计数回调；线性内存分配和扩容新增区清零。
  字节数不包含分配器头部、碎片、平台线程/锁等系统分配，不能视为产品总内存需求。
- 使用 pthread worker：上游 ESP-IDF port 调用 `pthread_self()`，普通 FreeRTOS task 不满足该契约。

| 检查 | 通过条件 |
|---|---|
| hello | `run(42)=43`，调用一次 `env.host_add`；64 KiB 初始内存为零；成功扩容一页后旧数据保留、新页为零 |
| invalid_module | 错误 magic 被加载器拒绝并提供错误信息 |
| oob | 越界写产生 `out of bounds` trap |
| grow_huge | 超过声明的两页上限时返回 -1 |
| spin_pure | 不调用宿主的死循环产生指令预算 trap |
| spin_calls | 循环确实调用宿主，然后产生指令预算 trap |
| 50 次生命周期 | 加载、实例化、调用、销毁后分配字节数和次数回到基线；运行时销毁后归零 |

`elapsed_us` 包含模块加载、执行和销毁，不是单函数基准；host Debug 耗时不能推算 MCU 性能。
设备还输出内部堆、PSRAM、最大连续块、worker 剩余栈和堆完整性检查。

## 重现本地检查

从仓库根目录操作。依赖放在忽略的 `tmp` 下，不复制私钥：

```powershell
git clone --depth 1 --branch WAMR-2.4.5 https://github.com/wasm-micro-runtime/wasm-micro-runtime.git tmp/app-runtime-spike/deps/wamr
& 'C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe' esp32/tests/spikes/wasm_host/tools/make_fixtures.py
& 'C:/Program Files/nodejs/node.exe' --test esp32/tests/spikes/wasm_host/tools/test_fixtures.mjs
& 'C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe' -m unittest discover -s esp32/tests/spikes/wasm_host/tools -p test_check_log.py -v
```

若目录已存在，先核对 commit 和干净状态，不必重新克隆。生成器只用 Python 标准库；
Node 测试独立核对字节码语义，Worker 截断只用于证明两个样例确实是死循环。

在 Visual Studio x64 Native Tools 命令提示符中构建并运行 host：

```bat
C:\Espressif\tools\cmake\4.0.3\bin\cmake.exe -S esp32/tests/spikes/wasm_host/host -B esp32/tests/spikes/wasm_host/host/build -G Ninja -DCMAKE_MAKE_PROGRAM=C:/Espressif/tools/ninja/1.12.1/ninja.exe
C:\Espressif\tools\cmake\4.0.3\bin\cmake.exe --build esp32/tests/spikes/wasm_host/host/build
C:\Espressif\tools\cmake\4.0.3\bin\ctest.exe --test-dir esp32/tests/spikes/wasm_host/host/build --verbose --output-log C:/projects/Git_Projects/EEBadge/esp32/tests/spikes/wasm_host/host/build/host-probe.log
```

CTest 设置 15 秒超时。完成后用 `tools/check_log.py <日志路径> --platform host` 验收完整单轮日志。

## 设备固件构建

必须走本工程 UTF-8/EIM 包装器；使用独立的构建目录，不修改产品 sdkconfig：

```powershell
& 'C:/projects/Git_Projects/EEBadge/esp32/build_utf8.bat' -C 'C:/projects/Git_Projects/EEBadge/esp32/tests/spikes/wasm_host' -B 'C:/projects/Git_Projects/EEBadge/esp32/tests/spikes/wasm_host/build' -DIDF_TARGET=esp32s3 build
```

构建依赖已有的产品分区表与签名私钥，不生成新密钥。IDF 6.1 的最小 POSIX 声明适配见
[组件说明](components/probe_wamr/README.md)。编译和签名完成不代表板上运行通过。

## 当前设备的手动烧录与恢复

下面步骤仅适用于 2026-09-29 读取并备份的 COM12 ESP32-S3：16 MiB Flash、8 MiB PSRAM，
当前 `ota_1` 位于 `0x310000`，大小 `0x300000`。备份分区表及两个 OTA 选择条目已核对，
两个条目 CRC 有效，最新序号 8、状态 2（VALID），选择 `ota_1`。

运行测试会用串口实验固件替换当前应用，屏幕业务暂时停止。只写应用槽，不写 bootloader、
分区表、otadata、NVS 或 storage，不执行全片擦除。由于原位覆盖有效槽，**不能依赖自动 OTA 回滚**；
恢复依靠下方已备份的原槽。设备或启动槽发生变化后，须重新核对地址，不能沿用这些命令。

完整 Flash 备份：`tmp/app-runtime-spike/backups/com12-before-probe-20260929.bin`。
恢复用原应用槽：`tmp/app-runtime-spike/backups/ota1-before-probe.bin`，3,145,728 字节。
备份文件仅保存在本机忽略目录，不纳入版本控制；哈希见结果记录。

以下是手动写入命令；自动执行还需遵守本机 `guarding-hardware-writes` 的
`CODEX_ALLOW_HARDWARE_WRITE=1` 显式授权要求。命令写入会重启设备：

```powershell
& 'C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe' -m esptool --chip esp32s3 --port COM12 --baud 460800 write-flash --flash-mode keep --flash-size keep --flash-freq keep 0x310000 'C:/projects/Git_Projects/EEBadge/esp32/tests/spikes/wasm_host/build/wasm_host_probe.bin'
```

采集完整一轮（脚本会复位设备，等待 25 秒）：

```powershell
& 'C:/projects/Git_Projects/EEBadge/esp32/tools/dev/serial_capture.ps1' -Port COM12 -Seconds 25 | Set-Content -Encoding utf8 'C:/projects/Git_Projects/EEBadge/esp32/tests/spikes/wasm_host/build/board-probe.log'
& 'C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe' 'C:/projects/Git_Projects/EEBadge/esp32/tests/spikes/wasm_host/tools/check_log.py' 'C:/projects/Git_Projects/EEBadge/esp32/tests/spikes/wasm_host/build/board-probe.log' --platform esp32s3
```

测试结束后恢复原应用槽（也属于硬件写入）：

```powershell
& 'C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe' -m esptool --chip esp32s3 --port COM12 --baud 460800 write-flash --flash-mode keep --flash-size keep --flash-freq keep 0x310000 'C:/projects/Git_Projects/EEBadge/tmp/app-runtime-spike/backups/ota1-before-probe.bin'
```

恢复后重新抓启动日志，核对运行的是原 `eebadge` 应用，并人工确认原界面恢复。

## 下一阶段的边界

板端这轮通过后，再做独立 App 包的持久化、安装/升级/卸载、API 版本与权限，以及生产 UI 共存。
当前实验不证明任意恶意 App 安全、加载超时、宿主调用阻塞可终止、长期碎片控制、AOT 安全或生产性能。

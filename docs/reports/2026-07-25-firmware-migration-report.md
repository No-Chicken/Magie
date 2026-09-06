# EEBadge ESP32-S3 固件迁移验收报告

## 1. 范围与边界

- 目标仓库：`C:\EEBadge-fw`
- 目标分支：`feature/eebadge-firmware-port`
- 目标硬件：Waveshare ESP32-S3-Touch-AMOLED-1.75C
- 目标环境：ESP-IDF 5.5.4、FreeRTOS、LVGL 9
- 固件来源锁：EEPaki `2e0e6af7a3f4e065b4a0da4cb6090fe983ff0ca2`
- 视觉与交互来源锁：Simulator
  `8c680fed0d8af7aadf08e38ac7f8d51e468fc04f`
- EEBadge 上游基线：
  `6e2ea1a3dabcdaa7b24280ebcc3853bec5bd6569`
- `C:\EEPaki-fw` 和 EEPaki `simulator/` 只读，迁移过程未修改。
- 本轮只做本地提交；没有向 `origin` 推送。
- 本地分支名只使用功能语义，不含 `codex`、`agent`、`agents` 等身份字样。
  产品功能名 `Codex Usage` 不受此规则影响。

## 2. 最终架构

依赖方向固定为：

```text
main
  -> bsp_eebadge
  -> app_events
  -> app
  -> ui

app
  -> Domain
  -> Demo Provider
  -> Task
  -> app_events

ui
  -> App Descriptor
  -> Controller
  -> View
  -> Animation
  -> app_events
```

关键约束：

- `app` 与 `ui` 不直接依赖，通过固定长度、带版本的 typed event 通信。
- 业务侧只有一个 20 ms runtime task；事件 handler 只做零等待命令入队。
- UI 侧只有一个 20 ms LVGL timer 消费状态，所有 LVGL 对象操作留在 LVGL 上下文。
- 页面严格执行
  `build -> on_enter -> on_leave -> transition complete -> destroy`。
- Launcher 只枚举公开 App descriptor，不包含具体 App 私有头文件。
- 动画仅消费 UI 渲染状态，不读取 Domain、Provider、网络或硬件。
- 图片、字体和来源映射均有 commit 与 SHA-256 锁。

详细规范见 `docs/architecture/firmware-architecture.md`。

## 3. 功能与交互

| 模块 | 实机固件行为 |
|---|---|
| Launcher | 四个 App 单页卡片；滑动等待释放且不触发点击；独立点击进入 |
| Weather | 8 个英文场景；沉浸式大图标；每 7 秒自动轮转；左右手势循环切换 |
| Wallpaper | 4 张壁纸；画廊/全屏；长按返回 |
| Pomodoro | 英文界面；1–60 分钟 roller；仅释放时提交；滚动期间不重建对象 |
| Codex Usage | 4 组离线 demo；翻页与 Refresh；不初始化 Wi-Fi/蓝牙 |
| 通用返回 | App 圆面长按返回 Launcher |

Weather 场景顺序固定为：
Sunny、Cloudy、Overcast、Rain、Thunder、Snow、Haze、Unknown。

## 4. 显示性能配置

- 物理画布：466×466 RGB565。
- PSRAM 全屏双缓冲。
- CO5300 QSPI 分块传输，每块 50 行，队列深度 1。
- LVGL 刷新周期 15 ms。
- LVGL adapter 任务内部栈 16 KB。
- 保持 240 MHz 标称主频，不采用超规格超频。
- 优先使用局部 invalidate、业务/UI 解耦和 DMA/PSRAM 管线降低全屏慢刷。

## 5. 自动验证

最终交付前执行：

```powershell
cd C:\EEBadge-fw\esp32
.\tools\doctor.ps1 -Port COM3
.\tests\run-tests.ps1 -Suite all
.\tools\build.ps1 -Clean
.\tools\flash.ps1 -Port COM3
.\tools\monitor.ps1 -Port COM3
```

测试范围包括：

- 分支命名与架构依赖门禁。
- typed event、队列满载策略和业务 runtime。
- Domain、Demo Provider、页面生命周期和 LVGL 所有权。
- Launcher、Weather、Wallpaper、Pomodoro、Codex Usage 交互契约。
- Weather 8 场景、英文文案、字体与图片锁。
- 显示性能配置、无线协议栈禁用、BSP 与设备安全配置。
- 来源锁、来源映射、构建环境和构建产物契约。

## 6. 最终产物登记

ESP-IDF 会把当前 Git 提交号写入应用描述符，因此任何用于记录哈希的后续文档提交
都会再次改变二进制哈希。为避免报告形成自引用值，最终产物以烧录前由构建脚本
生成并校验的 manifest 为唯一真源，具体哈希在交付回执中从该 manifest 报告：

- 应用镜像：`esp32\build\eebadge.bin`
- 构建清单：`esp32\artifacts\build-manifest.json`
- 应用镜像大小：2,473,008 bytes
- 应用镜像 SHA-256：以最终 `build-manifest.json` 为准
- 分区余量：1,721,296 bytes（41%）
- 全量测试：16/16 通过，0 失败
- COM3 烧录：交付前必须通过 `flash.ps1` 的镜像哈希校验
- 串口启动稳定性：交付前必须通过 `monitor.ps1` 检查 reset reason、panic、WDT
  和 brownout

## 7. 实机视觉验收

自动测试与串口日志不能替代真实圆屏的最终视觉检查。烧录后由用户执行以下路径：

1. Launcher 四页左右滑动和点击进入。
2. Weather 停留至少 60 秒，确认 8 场景自动轮转；再左右手动切换。
3. Wallpaper 画廊、全屏与长按返回。
4. Pomodoro 打开时间设置，连续快速滚动 roller 后释放，确认不重启。
5. Codex Usage 翻页并多次 Refresh。
6. 全程确认无方框乱码、全屏慢刷、触控误触、页面反复重建或设备重启。

在用户确认上述实机结果前，不宣称视觉验收完成，也不向远端推送。

## 8. Wallpaper BLE cooperative shutdown review

- The wallpaper I/O worker now owns an atomic stop request and a dedicated
  worker-exited signal. It finishes an in-flight status publication or active
  factory reset, signals from its own task context, and then deletes itself.
- Stop uses a finite 5-second wait and never externally deletes the worker.
  A timeout preserves the worker, transport, queues, semaphores, and retry
  state; the next stop/rollback retries cleanup.
- Transport deinit has no polling loop. It closes new notification acquisition
  and returns `ESP_ERR_INVALID_STATE` if a notification is still in flight.
- Runtime-start rollback propagates stop failures and remembers pending worker
  cleanup before allowing a fresh start.
- Strict TDD evidence: the new host shutdown-state test and architecture gate
  first failed against the old external-delete/unbounded-wait implementation,
  then passed after the cooperative implementation.
- Verification: host suite 2/2, architecture suite 12/12, source-integrity,
  notification-guard concurrency regression, and a controlled full-clean
  ESP-IDF build all passed.
- Clean-build image: `esp32\build\eebadge.bin`, 2,626,752 bytes,
  SHA-256 `88eeec9d97f5b72a9ad0e858e8acc93e4a55899129bc94967865ed93f130ec92`.
- No device flash, serial monitor, Simulator, Flutter, or remote push was run
  for this review.

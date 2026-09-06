> 2026-09-06 退役说明：本文的独立 Launcher、旧 UI apps/controllers、全局设置浮层、旧手势与专属资源描述属于历史记录；对应源码和纯 UI 测试已删除。现行入口与验证见 esp32/README.md，混合历史审计见 esp32/tests/historical/README.md。

> 历史文档：本文件描述 main 合并前的 EEPA/SPIFFS/独立 Launcher 实现。2026-09-06 起当前固件按用户决定采用 main UI、EEGF/EENV 和裸 asset_store；现行合同见 [main 实现合同](../handover/2026-09-06-main-compressed-animation-app-brief.md)，集成取舍见 [清单](../handover/2026-09-06-main-alignment-inventory.md)。旧协议不进入当前固件运行时。

# EEBadge 固件架构规范

## 1. 文档地位

本文档是 EEBadge ESP32 固件的长期架构真源。任何新增页面、业务服务、设备能力、
任务、动画或板卡支持都必须遵循本文档。若实现与本文档冲突，应先修改并评审架构，
再修改代码，不能通过临时依赖绕过分层。

当前架构基线：

- 合成基线：`origin/main@0e1d59259baba7eb5a5e699e00e611bb3c8b73c5`
- 最终候选：`codex/integrate-main-dev-hybrid@HEAD`。文档提交前的生产实现
  tip 是 `7ab09d13ae2d5453f0d02a62cea9e90ae9f472e8`，其后的测试基础设施
  修复是 `14ca98b100582623472ade5d9fd63dafb75ba062`；文档不能用未知的自身
  提交哈希替代 `HEAD`。
- 最新 main 合并：`d896dac58f8e16cde2d2966aa806942e4b0973b1`，父提交按顺序为
  `c99ae646676986a2d7b6c285319ce8cbb230cc5b` 与
  `0e1d59259baba7eb5a5e699e00e611bb3c8b73c5`；Sheet 状态时序修复为
  `7ab09d13ae2d5453f0d02a62cea9e90ae9f472e8`。
- 固定增量：animated
  `0f5b59bfd6de6051604ea00d82417166ebcd0aed`、rebind
  `0256c02b292109ae31419ad97f32296f7e45a74a`
- 实机功能来源：EEPaki
  `2e0e6af7a3f4e065b4a0da4cb6090fe983ff0ca2`
- 视觉与交互来源：Simulator
  `8c680fed0d8af7aadf08e38ac7f8d51e468fc04f`
- 目标硬件：EEBadge V1（16 MiB/CST820）与 EEBadge S3 / Waveshare
  ESP32-S3-Touch-AMOLED-1.75C（32 MiB/CST9217）
- 目标系统：ESP-IDF 5.5.4、FreeRTOS、LVGL 9.5.0

`main` 在 `9154b535dccc44b19bcb6fce51d3ab267e3c86c2` 反向删除过
`42b58821b3ab2f9824b03448c97286295c3a1f6a` 的 dev 功能。因此本架构不是从
`main` 到 `landin-dev` 的简单快进：集成分支以 `main` 的 Wallpaper/Sheet/svc/BSP
为外壳，语义恢复 dev 的 typed runtime、应用、存储和测试，再显式合入动画与
Rebind 历史并完成统一 Wallpaper 导航。随后又语义合入 `0e1d592` 的 UI/BSP 更新，
而不是覆盖已经评审的双板、Wallpaper、Rebind 与存储合同。

EEPaki 和 `simulator/` 只作为功能、视觉和资源来源。目标固件不能在编译期引用它们，
迁移过程中也不得修改 `simulator/`。

## 2. 顶层结构

```text
EEBadge/
├── app/                         手机端或上位应用，独立于 ESP32 固件
├── hardware/                    硬件资料
├── esp32/
│   ├── main/                    启动编排
│   ├── components/
│   │   ├── bsp_eebadge/         板级能力与显示、触摸、存储
│   │   ├── esp_lcd_touch_cst9217/
│   │   ├── eebadge_storage/      通用 NVS/SPIFFS 适配器
│   │   ├── wallpaper_animation/  严格 raw EEPA v2 校验与只读播放器
│   │   ├── app_bridge/          跨任务、跨组件通信
│   │   ├── app/                 业务状态、服务、Provider、任务
│   │   ├── svc/                  设置等同步业务服务
│   │   └── ui/                  LVGL 页面、视图、动画和资源
│   ├── partitions/              Flash 容量布局
│   ├── tests/                   架构、主机与设备契约测试
│   └── tools/                   构建、烧录、调试、资源导入工具
└── docs/
    └── architecture/            长期架构文档
```

不得在 `esp32/components/` 下增加一个包含旧工程全部代码的 `legacy`、`product` 或
`power_pico` 总组件。迁移必须按职责进入既有组件。

## 3. 组件依赖图

允许的编译依赖为：

```text
main
 ├── ui
 ├── app
 ├── svc
 ├── bsp_eebadge
 └── app_bridge

ui
 ├── bsp_eebadge
 ├── app_bridge
 ├── svc
 ├── wallpaper_animation
 └── lvgl

app
 ├── app_bridge
 ├── bsp_eebadge
 ├── eebadge_storage
 ├── wallpaper_animation
 └── ESP-IDF/FreeRTOS 的非 UI 基础组件

svc
 ├── bsp_eebadge
 ├── eebadge_storage
 ├── esp_timer
 └── esp_hw_support

bsp_eebadge
 ├── ESP-IDF 硬件驱动
 ├── Espressif LCD/LVGL adapter
 └── profile-scoped touch driver
      ├── V1: eebadge_touch_cst820 + esp_lcd_touch_cst816s
      └── S3: esp_lcd_touch_cst9217

app_bridge
 ├── freertos
 └── esp_event
```

硬性禁止：

- `app` 依赖 `ui`、LVGL、板卡头文件或具体 GPIO；`app` 只能通过 BSP 的公共能力 API 读硬件。
- `ui` 依赖 `app` 的内部实现、Provider 或业务任务。
- `bsp_eebadge` 依赖 `app` 或 `ui`。
- `app_bridge` 依赖 `app`、`ui`、`bsp_eebadge` 或 LVGL。
- 一个 UI App 直接依赖另一个 UI App 的内部头文件。
- 动画模块直接读取 Provider、缓存、网络服务或设备驱动。
- `main` 包含页面构建、业务判断或长期运行循环。

这些限制必须同时由 CMake target 依赖和源码 `#include` 静态门禁验证。

## 4. 各层职责

### 4.1 `main`

`app_main()` 只执行以下启动顺序：

1. 唯一一次调用 `nvs_flash_init()`，把可用性结果显式交给 `app` 与 `svc`；失败
   只记录并降级，绝不全局擦除 NVS。
2. 启动 `bsp_eebadge` 显示、触摸和 LVGL adapter。
3. 初始化 `app_bridge`，再初始化 `svc` 以恢复同步设置状态。
4. 持有 LVGL 锁调用 `ui_init()`。
5. 调用 `app_start()` 启动业务任务。

失败必须记录明确阶段和错误码。`main` 不负责重试策略、页面跳转或 Demo 数据生成。

### 4.2 `bsp_eebadge`

BSP 对上只暴露稳定、板卡无关的能力 API：

- 显示启动、锁、亮度和旋转。
- 触摸输入注册。
- 按键、IMU、RTC、音频、供电和电池能力。

引脚、显示几何、控制器型号和装配能力只能位于：

```text
components/bsp_eebadge/boards/<board>/board.h
```

上层代码只能检查稳定能力，不能检查芯片型号或 GPIO。显示缓冲、DMA、PSRAM、
刷新区域对齐、PPA 和撕裂规避全部由 BSP 管理。

当前两个一等 profile 共用公共 BSP API：默认 `eebadge_v1` 是 16 MiB Flash、
CST820；可选 `eebadge_s3` 是 32 MiB Flash、CST9217。V1 的 CO5300 LCD QSPI
pixel clock 是经上游板卡验证的 80 MHz；S3 保持 40 MHz，直到 S3 专属信号完整性
测试证明 80 MHz 安全。两者都使用 466×466 RGB565、双全屏 PSRAM buffer、深度
为 2 的传输队列、8 行有界 SPI transfer 和 64 KiB 内部 DMA/控制内存保留；板型
只通过 Kconfig/profile 与各自 `board.h` 进入 BSP。构建工件里的
`flash_freq=80m` 是外部 Flash 总线参数，与 LCD QSPI pixel clock 是两个独立合同，
不得据此把 S3 LCD 提升到 80 MHz。

### 4.3 `app_bridge`

`app_bridge` 是叶子组件，也是 `app` 与 `ui` 的唯一通信通道：

1. **UI 数据队列**：业务到 UI 的有序类型化状态。
2. **事件总线**：触控产生的业务命令、语言切换、连接状态、低电量等离散事件。
3. **最新值快照**：运动和电量等只关心当前值的连续测量数据。

事件和消息必须是有版本、定长、无裸指针所有权的值对象。生产者不能把栈对象地址、
LVGL 对象或组件内部结构交给消费者。队列满时必须有明确的丢弃或覆盖策略，并记录
诊断计数。

### 4.4 `app`

建议内部结构：

```text
components/app/
├── include/eebadge/app/         稳定公共入口
├── domain/
│   ├── weather/
│   ├── pomodoro/
│   ├── codex_usage/
│   └── wallpaper/
├── providers/
│   └── demo/
├── tasks/
└── app.c
```

- `domain`：纯业务模型、状态机、解析和格式化，不感知硬件与 LVGL。
- `providers`：为 Domain 接口提供 Demo、网络或存储实现；Provider 不依赖 UI。
- `tasks`：调度 Provider 和 Domain，将不可变状态快照投递给 UI。
- `app.c`：只组装并启动业务模块。

Weather 的单次打开会话快照、Pomodoro 计时与设置、Codex 用量数据等状态由
`app` 持有。UI 只能发送命令并渲染收到的状态。

### 4.5 `ui`

建议内部结构：

```text
components/ui/
├── include/
├── common/                      页面管理、手势、通用控件、i18n
├── pages/                       startup、launcher、settings 等系统页面
├── apps/
│   ├── weather/
│   ├── pomodoro/
│   ├── codex_usage/
│   └── wallpaper/
├── animations/
│   ├── weather/
│   ├── pomodoro/
│   ├── codex_usage/
│   └── common/
├── assets/
├── fonts/
└── ui.c
```

每个页面或 UI App 都是自包含模块。允许依赖 `common` 和自身的动画、资源；不允许
读取其他 App 的私有状态。通用页面管理器只认识页面描述符，不认识具体业务。

## 5. 页面生命周期

通用页面描述符固定为且只能为四个字段：

```text
name
build
destroy
on_notify
```

规则：

- `build` 只创建当前页面对象和页面本地 LVGL timer。
- App 的 activate/deactivate 不进入通用页面描述符；由 page-manager observer
  转发给 `app_registry`，Wallpaper 的同步离场停止也通过同一 composite observer。
- `destroy` 清空静态 widget 指针并释放页面拥有的非 LVGL 资源。
- 页面切换动画完成后才能销毁上一页状态。
- 回调不得持有已经随 screen 删除的 LVGL 对象。
- 全局 Timer 只能用于全局消息泵；业务 App 的动画 Timer 由对应 App 创建和销毁。

Launcher、Weather、Pomodoro、Codex Usage 和 Wallpaper 的触控路径沿用 Pico 模式，
但生命周期必须通过上述接口实现。

页面管理器采用常驻根页面与单一在途切换模型：

- Startup 只进入 `launcher`；Launcher screen 是唯一 resident root。
- Launcher 进入 App 用 `MOVE_LEFT`，App 返回用 `MOVE_RIGHT`。空栈 fallback 只回
  Launcher，并且只有 `ESP_ERR_NOT_FOUND` 触发 fallback。
- 每次进入 Wallpaper 都创建一个新的 View/Runtime visit 并请求当前 catalog；离开
  Wallpaper 会清理全部 page-scoped native image、cache、player、timer 和 token。
- 有动画的切换先构建目标页并通知旧页离开，目标页进入后，旧页的 `destroy`
  必须等待屏幕切换动画结束。
- 快速反向/覆盖导航必须保留 `flush_pending_destroy()` 的 exact-once ownership，
  不能覆盖待销毁页面描述符或错误删除常驻 Launcher。
- 页面拥有的手势绑定随页面根对象删除而释放。页面 `destroy` 必须清空所有静态
  widget/timer 指针，下一次进入只能从新建 screen 重建。
- `app_registry` 只保存公开的 `ui_app_descriptor_t`，Launcher 和状态路由不得包含
  具体 App 的私有 controller 头文件。全局 UI timer 仅把状态路由给当前 App。
- 每个公开 App 描述符同时提供显示名、页面生命周期、Launcher 图标渲染入口和
  状态消费入口。Launcher 只能枚举该描述符，不得 include App 的 View/Controller。
- Launcher 左右手势必须在改变卡片前调用 `lv_indev_wait_release()`，确保一次滑动
  不会继续产生 Click 并误开 App；只有独立点击当前卡片才能进入 App。
- App 页面每次 `on_enter` 通过 `APP_UI_CMD_REQUEST_STATE` 请求最新值快照，避免
  因页面未激活时丢弃旧 UI 消息而显示空白或过期状态。
- Weather 页面 `on_enter/on_leave` 必须通过 `OPEN_APP/CLOSE_APP` 管理一次会话，
  并在进入时发送 `REQUEST_STATE`。Weather 每个 App 会话只生成一个快照；八种
  视觉 condition 仍是表现资源。tick、滑动和 `REQUEST_STATE` 都不得重新生成
  数据，只有 close 后再次 open 才能生成新快照。Weather View 与动画只消费英文
  快照和资源对象，不得读取 Provider 或 Domain。
- Pomodoro 时间滚动只在 UI 内维护候选值，`LV_EVENT_RELEASED` 后才发送一次
  `SET_DURATION`；滚动动画期间不得高频投递命令、修改业务计时器或保留已删除
  roller 指针。
- Codex Usage View 只消费四种离线 demo 快照；翻页与刷新均通过强类型命令。
  UI、Controller 和动画目录禁止 include Wi-Fi、Bluetooth、HTTP、Service 或
  Provider。

### 5.1 Simulator 交互保真契约

Wallpaper、Weather、Pomodoro 和 Codex Usage 的当前 Simulator 是视觉与交互真源。固件迁移
必须保留 Simulator Launcher 图标的对象几何和颜色，不得用简化字形替代；同时不得
把 Simulator 作为编译期或运行时依赖。

四个 App 的退出均为 2,000 ms 进度长按：业务运行时从单调时钟推进进度，达到 100%
只进入待确认状态，不得自动退出；完成后的 release 才确认退出。提前 release 以及
`PRESS_LOST`、`INDEV_RESET`、`CANCEL`、`on_leave` 或 `destroy` 必须取消未完成或
待确认的长按，并将进度复位，页面保持在当前 App。

`launcher` 是启动页之后唯一常驻根页面；从 Launcher 打开 Wallpaper 或其他 App
只执行一次普通 push。完成确认的嵌入式 App 退出使用向右 pop；仅当返回栈为空且
返回 `ESP_ERR_NOT_FOUND` 时才回退到 `goto_root("launcher")`。Wallpaper 的图库、
预览和退出均属于同一个 App visit。页面 push/pop 的方向由 Page Manager 统一拥有。

交互职责必须保持如下分层：

- View 拥有 LVGL 对象、事件绑定、进度渲染和回调注册幂等性。
- Controller 将 View 回调转换为强类型命令，并渲染已发布的快照。
- task/Domain 拥有计时、进度、取消、release-confirmed 退出和页面状态。
- Page Manager 拥有动画与直接两种屏幕生命周期。

稳定父对象在重复渲染后不得累积长按或手势事件描述符；注册必须幂等。主机测试必须
覆盖重复 render 后的一次输入序列，确保只产生一次对应命令和状态转换。
Weather 的长按进度状态更新只能原位更新进度弧和提示文字，不得清空内容对象、
重建天气场景或重启动画；只有 condition、theme、status、温湿度或英文文案等内容
字段发生变化时，Controller 才能重新渲染 Weather 内容。

### 5.2 Pomodoro 最终所有权

Pomodoro 恢复后的职责边界固定如下：

- Domain 独占阶段、各阶段配置时长、当前剩余时间、专注序号、运行/暂停状态，以及
  2,000 ms、到达 100% 后仍需 release 确认的退出长按时序。
- task 只把强类型命令映射到 Domain，并将 Domain 状态映射为强类型值快照。
- Controller 在一次页面生命周期内只拥有一个固定 View 实例，只负责把 View 的
  强类型回调转换为命令，以及把已发布快照原位交给该 View。
- View 只拥有持久 LVGL 控件、事件绑定和设置弹层中的临时 roller 候选值；候选值
  不是业务计时状态。
- Page Manager 独占带动画和直接两种页面生命周期；导航到当前页必须为 no-op。
  确认退出使用向右 `pop` 返回 Launcher；仅当返回栈为空时才回退到根页面 Launcher。

禁止按 tick 重建 View、在 Controller 中计算经过时间、通过异步渲染队列更新页面，
或恢复旧 View bridge。打开设置必须先取消退出长按，并且仅在计时运行时暂停；
Cancel 不恢复计时也不提交时长，Confirm 必须发送当前阶段和选定秒数。
`RELEASED` 与 `PRESS_LOST` 都必须校验 roller 候选值。固件内所有可见 Pomodoro
文案必须使用英文。

## 6. 动画边界

动画模块只接受以下输入：

- LVGL 对象。
- 经过 UI controller 转换的只读渲染状态。
- 时间、方向、缓动曲线等表现参数。

动画模块禁止：

- 调用业务 Service 或 Provider。
- 修改 Domain 状态。
- 发起网络、存储或硬件操作。
- 自行决定页面路由。

Weather 动画负责八种天气的图形、插值和转场，不负责决定当前场景。Pomodoro 动画
负责环形进度、数字滚动和设置滑动，不负责计时状态机。

公共动画、字体和图片遵循以下资源边界：

- `components/ui/animations/common/` 只包含输入为时间、方向和展示参数的纯表现计算；
  App 专用动画必须位于对应 App 的动画目录。
- 图片只位于 `components/ui/assets/`，并由 `assets-lock.json` 固定来源提交、
  SHA-256 和关键尺寸。Weather 使用锁定的最新模拟器大图标版本，不能回退为旧的
  小图标资源。
- Weather 八场景使用 Simulator 沉浸式比例：一体化太阳基准 448、云/雨/雷/雪
  主体 416、雾霾/未知主体 400、粒子 288（LVGL 256 为 100%）。View 负责对象层级
  和比例，Animation 只负责旋转、呼吸、漂移和粒子运动。
- 字体只位于 `components/ui/fonts/`，由 `font-lock.json` 固定生成器版本和输出
  SHA-256。当前实机 UI 使用英文模式和 12/16/18/20/22/28/36/38/58 九档字体；
  UI 文案不得使用语料未覆盖的字符。
- Domain、Provider 和业务 task 禁止 include 或引用字体、图片和动画符号。
- 资源更新必须通过 source lock/source map 审查、哈希验证、ESP-IDF 构建、
  framebuffer 字形/圆盘边界测试与实机复核。

## 7. 并发与 LVGL 所有权

LVGL 不是线程安全的：

- LVGL adapter 工作线程拥有 LVGL timer handler。
- UI 数据队列由 LVGL timer 在 LVGL 上下文中抽取，抽取后可直接更新 widget。
- `esp_event` handler 不在 LVGL 线程；若触碰 UI，必须持有
  `bsp_display_lock()`。
- `app` 任务禁止调用任何 LVGL API。
- 禁止另建任务重复调用 `lv_timer_handler()`。
- 页面切换、动画完成回调和对象删除必须在 LVGL 上下文执行。

## 8. 显示性能

性能优化顺序固定为：

1. 保持 CO5300 刷新区域的 2 像素对齐。
2. 使用 PSRAM 双缓冲并保留 DMA 传输队列。
3. 优先局部 invalidate，避免无意义的全屏重绘。
4. 将纯动画数据与业务更新解耦，避免业务任务阻塞 LVGL。
5. 测量后再启用 PPA、提高 buffer height 或调整刷新周期。

任何优化不得把驱动细节泄漏到 UI，也不得通过增加第二个 LVGL timer handler 获得
表面帧率。

当前生产显示路径固定使用两个全屏 PSRAM draw buffer、QSPI transaction queue
depth 2、最多 8 行的有界 DMA transfer 和 64 KiB 内部内存保留。原生 `lv_image`
合成、物理圆形 mask、render/flush/TE diagnostics 必须保留；旧的 Wallpaper
pre-submit composition callback 已移除。当前
`tear_avoid_mode` 是 `ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE`；TE sync 与 direct
PSRAM DMA 均未启用，生产 BSP 不得设置 `psram_dma_direct`。只有在固定 ESP-IDF
版本支持相应字段、双板实测 TE 走线/时序和 DMA 稳定性，并重新评审内存余量后，
才能更改这些约束。

## 9. 迁移与来源管理

- 迁移以行为和公开契约为单位，不复制旧工程顶层目录。
- 来源文件和目标文件必须维护映射、来源提交和 SHA-256。
- `esp32/porting/source-lock.json` 是来源提交真源，
  `esp32/porting/source-map.json` 是职责映射和完整来源集 SHA-256 真源；来源升级
  必须同时评审二者。
- `esp32/tools/import-source.ps1` 只能通过 Git 对象数据库读取锁定 blob；不能读取
  来源工作树文件，不能覆盖已存在目标，不能接受重解析点或越界路径。
- 来源仓库当前 HEAD 可以位于其他分支；只要锁定 commit 对象存在，导入器必须按
  `source-lock.json` 的完整 commit 读取 blob，不能隐式改用 HEAD。
- `simulator/` 不作为 include path、CMake component 或运行时依赖。
- 视觉资源可复制到 `ui/assets`，业务模型可迁入 `app/domain`，但迁移后由
  EEBadge 独立拥有。
- 原 Power-Pico 路径只记录在迁移报告，不在目标工程保留兼容目录。

## 10. 架构门禁和验收

每次变更至少通过：

- CMake 组件依赖无环检查。
- 禁止 include/target 依赖检查。
- Domain 和 Provider 主机单元测试。
- 页面生命周期、Timer 所有权和事件负载测试。
- 466×466 framebuffer 圆盘边界与关键页面截图检查。
- ESP-IDF clean build。
- 对目标板显式烧录、启动日志和重启原因检查；没有实际执行时必须标为
  `NOT RUN`，不得由 host fault injection 或 clean build 推断为实机 PASS。
- Launcher、Weather 单会话快照稳定性与八种视觉 condition、Pomodoro 设置滑动、
  Codex 和 Wallpaper 实机交互验收。Weather 的 tick、滑动和 `REQUEST_STATE`
  不得重新生成数据，只有 close 后再次 open 才能生成新快照。

## 11. Git 与发布边界

- 当前集成交接分支：`codex/integrate-main-dev-hybrid`；这是自动化隔离工作树的
  精确 branch-policy 例外，不改变普通人工开发分支的命名规则。
- 所有本地开发分支必须使用 `feature/`、`fix/`、`docs/`、`refactor/` 等功能语义
  前缀；分支名不得包含 `codex`、`agent`、`agents` 或其他自动化工具、模型身份
  字样。
- 迁移阶段允许本地提交，不允许 push。
- 推送前必须提供提交列表、文件范围、构建结果、固件哈希和实机结果，并取得用户
  明确确认。
- 不得直接向 `main` 推送。

## 12. `app_bridge` 类型化契约

- App、状态和命令 ID 分别定义在
  `eebadge/events/app_event_ids.h`、`ui_state.h`、`ui_command.h`；业务层和
  UI 层不得另建重复枚举。
- `app_ui_msg_t` 与 `app_ui_command_t` 都是固定大小值对象，必须携带
  `version`、`size`、`app_id`、`type`、`sequence` 和 `timestamp_ms`。
  payload 只能使用定长结构或 union，禁止传递裸所有权指针。
- UI 状态队列固定容量为 16，保持已入队消息 FIFO；队列满时拒绝最新消息并返回
  `ESP_ERR_NO_MEM`，不得阻塞业务任务。成功投递、成功接收、满队列丢弃和非法
  消息必须进入 `app_bridge_diagnostics_t` 诊断计数。
- UI 到业务层的动作统一封装为 `app_ui_command_t`，通过
  `APP_EVT_UI_COMMAND` 投递到 `esp_event` handler；UI 不得直接调用 Domain、
  Provider 或业务 Task。
- `app_bridge_init()` 和 `app_bridge_deinit()` 必须幂等并允许重新初始化。
  组件只删除自己创建的默认事件循环；若默认循环由外部预先创建，其生命周期仍由
  外部负责。

## 13. Domain 与 Demo Provider 契约

- `components/app/domain/` 只保存纯 C 值模型、状态机、缓存和格式化逻辑；
  `components/app/providers/demo/` 只提供本地确定性数据。两者都不得包含
  LVGL、BSP、控制器型号、GPIO 或 UI 对象。
- Weather 每个 App 会话只生成一个英文快照。Sunny、Cloudy、Overcast、Rain、
  Thunder、Snow、Haze、Unknown 八种视觉 condition 仍是表现资源，不是可轮转的
  Domain 数据。tick、滑动和 `REQUEST_STATE` 都不得重新生成数据，只有 close 后
  再次 open 才能生成新快照。
- Pomodoro Domain 独立持有 Focus、Short Break、Long Break 三阶段时长、运行/
  暂停/复位状态和长按进度。设置时长只接受 1 秒至 99:59，设置当前阶段时必须
  原子复位该阶段，UI 滚动动画不得直接修改计时字段。
- Codex Usage Domain 独立持有缓存、格式化、页面和刷新状态；当前 demo provider
  固定提供 complete、partial、unavailable、refreshing 四组离线数据，不得发起
  网络请求。
- Wallpaper Domain 只持有页面、选择和长按状态；demo repository 只返回稳定的
  元数据 ID，图片所有权后续由 UI assets 层负责。
- 所有适配来源必须登记在 `esp32/porting/source-map.json`。天气 8 场景以锁定
  EEPaki 的 `weather_showcase` / `weather_visual_scenarios` 为行为来源，不能将
  Simulator 中含 LVGL 对象的 `weather_scene` 复制进 Domain。

## 14. 业务任务运行时契约

- `components/app/tasks/task_runtime.c` 是唯一长期运行的业务任务，以固定 20 ms
  周期推进四个应用状态机。Weather、Pomodoro、Codex Usage 和 Wallpaper 各自的
  task 模块保持为纯 C，不得自行创建 FreeRTOS 任务。
- `APP_EVT_UI_COMMAND` 事件处理器只能校验固定长度命令，并以零等待方式复制到
  运行时命令队列；不得在事件处理器内调用 Domain、Provider、LVGL、BSP 或
  `app_ui_post()`。
- 命令处理、Provider 读取、Domain 状态转换、快照构建和 `app_ui_post()` 都在
  业务运行时任务中执行。状态发布必须非阻塞；UI 队列满时，相应模块保持 dirty，
  在后续 tick 重试最新快照。
- Weather 每个 App 会话只生成一个快照。八种视觉 condition 仍是表现资源。
  tick、滑动和 `REQUEST_STATE` 都不得重新生成数据，只有 close 后再次 open
  才能生成新快照。
- Pomodoro 时长命令使用秒。转换为毫秒前必须按毫秒上限校验，避免整数乘法溢出。
  设置滚动过程不得阻塞业务任务，也不得直接修改 UI 对象。
- Codex Usage 与 Wallpaper task 只能发布值快照。Codex Usage 当前仅从四组离线
  demo 快照中选择；不得初始化 Wi-Fi 或 Bluetooth 协议栈。

## 15. Wallpaper BLE/Flash architecture

This section is the permanent contract for the implemented Wallpaper transfer
path. It documents existing ownership and does not grant new dependencies.

### 15.1 Components and dependency direction

`eebadge_storage is the generic NVS/SPIFFS persistence leaf`. It exposes only
generic key/value and blob operations and contains no Wallpaper, BLE, UI, BSP,
business, or application policy. NVS is the metadata boundary; SPIFFS is the
blob boundary.

`app_main` is the sole owner of `nvs_flash_init()`. It publishes one explicit
persistence-availability result before service/application startup; no component
may retry initialization or call global `nvs_flash_erase()`. Independent NVS
domains are `svc_settings`, `wp_repo`, `wp_auth`, NimBLE's library-owned domain,
and the reserved `app_state`. Owner and Rebind journal intentionally share
`wp_auth` because they participate in one fail-closed transaction. The legacy
`wallpaper` namespace is migrated by verified destination writes and commits
before legacy deletion; uncertainty preserves the old data and stops security
startup rather than manufacturing defaults.

`eebadge_storage alone owns SPIFFS mount, erased-partition detection, and first initialization`.
Every mount first calls ESP-IDF with formatting disabled. Only after that
mount fails may the storage leaf read the selected data/SPIFFS partition in
bounded chunks. It retries the mount once with formatting enabled only when
the complete partition was readable and every byte was `0xFF`. A missing
partition, any read error, or any non-erased byte fails closed without
formatting, preserving unknown or recoverable data. A null or empty partition
label retains ESP-IDF's default first-SPIFFS-partition selection semantics.
Wallpaper workers, providers, services, and business tasks never call
`esp_partition` or make formatting decisions.

`SPIFFS erased-partition scans use a 4 KiB bounded heap buffer and delay one FreeRTOS tick after each 64 KiB while data remains`.
The buffer is never placed on the 3,584-byte ESP main-task stack. Allocation
failure fails closed before any partition read, every post-allocation exit frees
the buffer, each read is at most 4 KiB, and the final read is shortened to the
remaining byte count. Scheduling delays do not relax the complete all-`0xFF`
requirement: a missing or zero-size partition, allocation/read failure, or any
non-erased byte still prevents formatting.

`protocol, transfer service, BLE provider, repository, business task, single-visit Wallpaper runtime, global rebind modal, Controller, View, native surface, and BSP image responsibilities remain separate`:

- the protocol owns byte codecs and semantic validation;
- the transfer service owns the transfer state machine and validation;
- the BLE provider owns Wallpaper-scoped NimBLE advertising, GATT callbacks,
  connection security, and bounded callback delivery;
- the repository owns gallery metadata, staging, committed blobs, recovery,
  and FIFO replacement;
- the Wallpaper I/O worker owns blocking persistence and transfer I/O;
- `task_wallpaper` owns business state and maps worker results to typed
  `app_bridge` values;
- the Controller maps typed UI events and state without loading or releasing
  BSP images;
- the single-visit Wallpaper runtime is the sole UI owner of the public BSP static
  image API, independent raw animation player, cache, and frame-token lifecycle;
- the View owns LVGL objects and rendering and knows nothing about the
  protocol, NimBLE, repository, or storage;
- `wallpaper_surface` is the View's private native image/lifetime helper, not
  a page, runtime, resident root, or second presentation;
- the BSP image implementation alone loads custom RGB565 pixels and owns the
  loaded image descriptor and buffer lifetime.

`NVS, SPIFFS, repository, transfer-service, and BLE initialization execute on the 12,288-byte Wallpaper I/O worker stack`.
The runtime starter may wait for the worker's explicit initialization result
to preserve synchronous rollback semantics, but it must never invoke those
worker-owned operations on the 3,584-byte ESP main-task stack. Initialization
failure is signaled before the worker exits, after which the starter performs
the same bounded resource cleanup used by task-creation failures.

`The ESP32-S3 target reserves 64 KiB of internal DMA memory, uses a PSRAM-first LVGL allocator, and pipelines two 7,456-byte QSPI transfers after BLE and the Wallpaper I/O worker start`.
The full-screen LVGL buffers remain double-buffered in PSRAM; this internal
reserve exists for the SPI master's bounded 8-row DMA bounce transfer and
must preserve allocator headroom above the measured post-BLE largest block.

`Advertising is Wallpaper-scoped and has no global, mobile, or Simulator dependency`.
It starts and stops with the Wallpaper session. Neither the mobile tree nor
the Simulator is a compile-time or runtime firmware dependency.

The only transfer and UI dataflow is:

```text
NimBLE callback -> bounded queue -> Wallpaper I/O worker -> protocol/transfer -> repository -> bounded result queue -> task_wallpaper -> app_bridge -> active Wallpaper app -> single-visit runtime -> native surface
```

The read-only display exceptions are:

```text
Wallpaper runtime -> BSP image API -> eebadge_storage (read-only blob)
Wallpaper runtime -> wallpaper_animation player -> eebadge_storage (read-only blob)
```

This exception does not permit any other UI dependency on app providers,
services, repositories, or storage, and it does not permit `app` to depend on
`bsp_eebadge`.

### 15.2 Bounded concurrency and value contracts

`Callback queue: capacity 8, produced by NimBLE callbacks and consumed by the Wallpaper I/O worker; command queue: capacity 8, produced by task_wallpaper and consumed by the worker; result queue: capacity 8, produced by the worker and consumed by task_wallpaper; app_bridge UI queue: capacity 16, produced by the business task and consumed by the LVGL timer`.
All producers and consumers are single owners; queue-full behavior is bounded
and non-blocking at callback and UI publication boundaries.

`NimBLE callbacks use zero-wait bounded copies, the Wallpaper I/O worker polls every 10 ms and performs at most one command action per iteration, and the LVGL timer polls every 20 ms`.
`Callbacks never call LVGL or Flash`. The business runtime has a 20 ms period,
drains at most two Wallpaper results per tick, and publishes only bounded
typed values. `The Wallpaper I/O worker is the only allowed long-running non-UI Wallpaper read/write I/O task; a bounded read-only wallpaper_animation player worker may read committed blobs and terminates on preview stop`.

`Wallpaper UI state is pointer-free and value-only`.
`UI state contains values and metadata only, never image pixels or owning pointers`.
It carries stable item IDs, counts, capacity, page metadata, blob keys,
transfer progress, and status; image pixels and owned image descriptors never
cross `app_bridge`.

### 15.3 Persistence, recovery, and gallery ownership

`NVS owns the Wallpaper Owner record and both manifest slots; SPIFFS owns the staging blob and committed custom blobs`.
The two manifest slots are generation-ordered, checksummed records.
`Recovery selects the newest valid manifest from the two slots, cleans staging, reconciles interrupted commits, and preserves valid data across normal upgrades`.
Unreferenced or partial committed blobs are reconciled without exposing an
invalid gallery entry.

`Factory reset removes Owner, both manifests, staging, and all custom blobs; the four immutable compiled built-ins remain`.
`The repository provides four immutable compiled built-ins plus dynamically reported custom capacity; the UI publishes only a pointer-free previous/current/next carousel window while stable item IDs remain value-owned`.
The four compiled descriptors are resolved only by the UI asset registry from
stable built-in asset keys. Hidden built-ins and unavailable or corrupt custom
entries remain part of durable repository accounting where required, but are
omitted from the visible catalog. Custom capacity comes from the repository
and Storage Info contract rather than a UI constant.

Catalog state carries an independent nonzero revision and a typed three-slot
window around the stable selected item. The zero-, one-, and two-item cases
degrade explicitly; three or more visible items materialize only previous,
current, and next. Commit, FIFO reserve eviction, delete, availability change,
and factory reset refresh this window without implicitly selecting a newly
uploaded item. Catalog and radio traffic have separate epochs, so stopping
advertising cannot invalidate carousel or playback results.

### 15.4 BSP image ownership and forbidden edges

`The BSP image API allocates the exact 434,312-byte RGB565 buffer from PSRAM, validates the canonical blob key and exact size, and owns descriptor lifetime`.
The single-visit Wallpaper runtime consumes the typed three-slot carousel contract
and never materializes more than three custom surfaces. It retains matching
ready entries by stable item ID and blob key and warms only missing custom
images, one per generation-fenced 20 ms LVGL timer tick. Every successful page
entry creates one native View/Runtime visit, posts a fresh catalog request, and
attaches exactly one private `wallpaper_surface`; the live custom-surface peak
remains three.

Every asynchronous warmup callback carries the shared runtime generation
token. Identity replacement cancels the scheduled timer, advances the
generation, and releases runtime-owned custom buffers through
`bsp_wallpaper_image_release`. Removed identities become stale, remain
borrowed through the current render, and are released only after replacement
descriptors are installed. Failed identities are not retried by unrelated
sequence or status updates.

The View receives only borrowed `const lv_image_dsc_t *` descriptors for the
duration of the Runtime-owned cache. It never owns or releases pixel
buffers, performs Flash I/O, or interprets blob keys.

Wallpaper interaction is an atomic descriptor-borrowing interval. From
`PRESSED` through authoritative acknowledgement, release, and settle
completion, the shared Runtime does not reconcile identities, load or release
images, allocate a replacement render tree, or rewrite labels. The View may
receive only a lightweight semantic acknowledgement for transition and delete
state. A horizontal drag is admitted only after the Runtime resolves a
ready cached target and successfully posts the navigation command; failure
clears the borrowed neighbor and keeps the current image at `x == 0`.

During that interval the Runtime retains only the newest value snapshot,
using wrap-safe sequence comparison, and applies it once after the View reports
interaction completion. Leave settles any pending interaction, hides each
native image and clears its source, retires surface borrows, then destroys the
cache, player, timers, tokens, surface, and visit Runtime. Typed Wallpaper state
received while the page is inactive cannot materialize or refresh page assets;
a later entry starts a fresh visit and posts a fresh catalog request.

The permanent rejected edges are:

```text
ui -> app/provider/service/storage
app -> bsp_eebadge
BLE callback -> LVGL or Flash
View -> protocol/NimBLE/repository
task_runtime -> raw BLE frame or image pixels
normal flash workflow -> erase_flash
```

Equivalently, `ui -> app/provider/service/storage; app -> bsp_eebadge; BLE callback -> LVGL or Flash; View -> protocol/NimBLE/repository; task_runtime -> raw BLE frame or image pixels`.
The legitimate read-only exceptions are exactly the shared-Runtime-to-public-BSP
static image path and shared-Runtime-to-independent-animation-player path
documented above; all other UI layering rules remain unchanged.

`Normal build and flash workflows never invoke erase_flash; normal upgrades preserve NVS and SPIFFS`.

### 15.5 Runtime capacity and board partition contract

Wallpaper capacity comes only from `esp_spiffs_info()` through the generic
blob-store geometry API. The repository reserves 65,536 bytes, accepts at most
5,242,880 bytes for one static/animated object, and keeps at most eight uploaded
manifest entries. It protects the selected item, chooses the minimal FIFO victim
set when reclamation is required, persists and verifies the new manifest before
unlinking victim blobs, and releases the single active staging reservation exactly
once on commit or abort. V1's production storage partition is 7 MiB; S3 v2 is
23 MiB. These sizes affect available capacity but never raise the per-object cap.

The 32 MiB S3 layout is versioned as `partitions_32mb_v2.csv`: 8 MiB factory
application followed by 23 MiB SPIFFS. The retained legacy
`partitions_32mb.csv` used 4 MiB app plus 27 MiB SPIFFS. Crossing those offsets
requires a full-device reflash and explicit data migration; it is not a normal
in-place upgrade. V1 remains `partitions_16mb.csv` with 8 MiB app and 7 MiB
SPIFFS.

### 15.6 Raw animated wallpaper playback boundary

The sole additional read-only display edge is:

```text
Wallpaper runtime -> wallpaper_animation player -> read-only storage
```

It is limited to loading an animated item's first frame and full-screen
playback. The dependency-light player lives outside BSP and owns exactly three
aligned 434,312-byte RGB565 PSRAM slots. It opens one persistent read-only blob
reader and reads each complete raw EEPA v2 frame directly into a free slot,
then verifies the frame CRC before publication. It has no record buffer,
whole-package cache, secondary pixel copy, or legacy decoder.

The active visit Runtime owns the player and frame tokens. On the LVGL thread it
wraps ready pixels in the same 466 x 466 RGB565 descriptor shape used by main's
static image path and releases tokens only after `wallpaper_surface` reports
draw completion or retirement. The player worker never calls LVGL or BSP-private
display code. Leave first clears each native image source and retires any frame
still borrowed by the surface, then asynchronously stops the worker and destroys
Runtime cache and player ownership. Absolute deadlines and late reanchoring stay
inside the player core.

This exception does not relax any existing prohibition: the Wallpaper I/O
worker remains the read/write transfer owner; View never reads storage; `app`
never depends on BSP; and `task_runtime` never receives animation bytes or image
pixels. EEPA v2 is the only current animation package; storage schema transition
clears old custom content rather than migrating or decoding it.

### 15.7 Request-driven Owner rebind

Wallpaper rebind keeps the existing ownership edge and specializes it as:

```text
NimBLE callback -> bounded queue -> Wallpaper I/O worker -> rebind session/coordinator -> Owner/journal/bond/staging ports
```

Callbacks only validate bounded metadata, copy the fixed frame, attach the
session epoch, transport generation, connection incarnation, handle, and peer,
then enqueue without waiting. They never mutate UI, NVS, SPIFFS, Owner, bond,
or coordinator state. The Wallpaper I/O worker exclusively owns arbitration,
the request deadline, passkey lifecycle, notification completion, transaction
effects, recovery, and value-only UI publication. This preserves the permanent
`BLE callback -> LVGL or Flash` prohibition.

The authorization model is one logical Owner and at most two physical bonds.
Only the persisted Owner identity passes media authorization. Two NimBLE slots
let a distinct old Owner bond coexist with a candidate until commit; an old
residual bond can encrypt transiently but cannot become a second logical
Owner. The worker binds each candidate to its complete transport stamps. The
worker may journal and arm the current connection descriptor before a later
accepted `IDENTITY_RESOLVED` event migrates it to a distinct resolved identity
or enters the previous-Owner collision rollback fence. Identity-dependent
effects after that event use the migrated descriptor or remain held behind the
collision persistence barrier. A successful distinct migration also rewrites
and verifies `PREPARED` with the exact resolved candidate before any Owner
commit; ambiguity faults the journal service and rolls back fail closed. RPA
identity resolution is therefore a stamped migration event, not a prerequisite
for the earlier `PREPARED` journal and passkey arm.

Opening Wallpaper only enables scoped advertising. Request-driven MITM begins
only after a valid Rebind REQUEST. First-request arbitration assigns the exact
connection/stamps/peer/nonce a fixed 30,000 ms window; same-candidate/same-nonce
retries are idempotent, while conflicting requests report BUSY without moving
the deadline. A persisted Owner does not make the device busy: a distinct phone
may start a replacement whenever no media upload staging or staging cleanup is
active. An active upload/cleanup rejects a new REQUEST with `BUSY/BUSY` and
leaves both Owner and transfer untouched. Passkey display and same-identity repeat pairing are accepted
only for that unexpired candidate. The Display Only passkey remains inside the
transport and value-only UI result; it is never serialized into GATT values.

The portable recovery journal is exactly 234 bytes, version 1, heap-free, and
CRC-32/ISO-HDLC protected. Its byte phases and layout are fixed: `EERJ` magic
at 0..3, version at 4, phase/record flags at 5, prior/candidate Owner lengths
at 6..7, nonzero little-endian generation at 8..11, zero-padded prior Owner
bytes at 12..43 and exact candidate Owner bytes at 44..75, canonical 77-byte
local and peer NimBLE security records at 76..152 and 153..229, then CRC over
0..229 at 230..233. Flags identify local/peer security presence,
`OWNER_COMMITTED`, previous-Owner presence, and same-identity; other bits fail
closed. Reboot forward recovery requires an exact durable candidate match;
an unrelated valid Owner preserves the journal and fails closed. The separate
16-byte generation record
is versioned, CRC protected, strictly monotonic, and prevents stale journal
replay.

Each canonical 77-byte security record is itself compiler-layout-independent:
peer address type is byte 0, address 1..6, bond count 7..8, key size 9, EDIV
10..11, RAND 12..19, LTK 20..35 and presence 36, IRK 37..52 and presence 53,
CSRK 54..69 and presence 70, sign counter 71..74, authenticated 75, and Secure
Connections 76. Every integer is little-endian; absent records are all zero;
boolean wire values are only 0 or 1.

Before any candidate is armed, the coordinator advances/verifies generation
and writes/verifies a `PREPARED` journal. For a distinct identity, the old bond
stays in the second slot. For same identity, the complete old bond snapshot
must be written and read back before the old record is deleted and NimBLE may
retry pairing. Owner persistence, exact current-connection authorization, and
verified `OWNER_COMMITTED` phase transition precede deletion of a distinct old
bond.

Boot reconciliation uses the persisted Owner plus journal phase as its source
of truth. `PREPARED` restores the prior/no Owner, restores the same-identity
snapshot when present, removes candidate residue, reconciles physical bonds,
and preserves staging. `OWNER_COMMITTED` retains the new Owner, reconciles away
the old bond, performs success-only staging cleanup, then clears the journal.
No-journal boot removes every bond not matching the current Owner. Cleanup
failure stays recoverable and is retried; it never authorizes two Owners.

Before the verified `OWNER_COMMITTED` phase, timeout, cancel, disconnect,
page/session close, SMP failure, Owner persistence failure, authorization
failure, or reboot rolls back or restores the prior/no Owner and preserves
pre-existing staging. After the new Owner is durably written, the exact current
connection is authorized, and `OWNER_COMMITTED` is verified, rollback is no
longer permitted. Failure to delete the distinct old bond, abort staging, or
clear the journal publishes terminal `ERROR/INTERNAL` while the persisted new
Owner remains the sole logical authority; boot reconciliation retries that
committed cleanup.

Every path preserves committed static and animated items. The committed path
alone performs success-only staging cleanup. Gallery/modal values remain
bounded, pointer-free copies. Rebind presentation is a compact transparent
`lv_layer_top()` popup routed before the active app. It does not obscure or
preempt Wallpaper navigation/playback. Its × control posts a typed local cancel;
the worker publishes `CANCELED`, disconnects the exact candidate, and keeps
Wallpaper advertising available for a later attempt.

Allowing any nearby phone to request the visible single-connection window is
an accepted proximity availability risk: an untrusted requester can occupy the
connection and repeatedly present the 30-second modal. It still cannot become
Owner without observing and confirming the device-displayed MITM passkey.

## 16. Launcher root, single Wallpaper, and gesture ownership

The current page topology is:

```text
startup -> launcher (only resident root)
launcher -> wallpaper / weather / pomodoro / codex_usage
app back -> launcher at the same selected item
top-edge down on any page -> one global Settings Sheet overlay
non-top down on wallpaper -> delete menu
```

One typed Wallpaper stream carries the four compiled built-ins plus uploaded
static and animated entries as a bounded previous/current/next window. Stable
item ID is repository truth. Each Wallpaper visit posts a fresh catalog request,
warms at most one of three slots per tick, and owns radio only for that visit.
There is no background Wallpaper root or second presentation.

One gesture arena owns every press sequence at a 12-pixel direction lock. The
priority is modal/current capture, Sheet control/open/top edge, non-top
Wallpaper-local input, page-local input, then tap. Ownership cannot
be stolen before RELEASE, PRESS_LOST, CANCEL or input reset, and one release
causes at most one navigation. Navigation and edge geometry come from runtime
display metrics rather than literal 464/466 values; fixed 466×466 image/BSP
contracts remain valid.

Settings Sheet is a passive, single-arena surface rather than a native LVGL
indev scroll recognizer. Its viewport remains fixed at `y == 0`; open and closed
are scroll offsets `0` and runtime Sheet height. The content child is at offset
0 and an equal-height spacer is at offset `height`, so all drag and settle
motion is expressed through scroll offset without moving the viewport. A single
top-layer 12-pixel sensor calls the Sheet drag API. A release from an intermediate
offset uses a 250 ms LVGL animation; an endpoint release may settle immediately.
Press begin and every drag update (including a clamped endpoint) publish
`DRAGGING`, and Wallpaper remains obscured until release and through any in-flight
settle. `SETTLED_OPEN` or `SETTLED_CLOSED` is published only after release,
immediately at an endpoint or when the animation completes. Sheet controls stay
under the Sheet content object, while the Sheet itself remains non-scrollable to
input and cannot become a second gesture owner.

The global Rebind popup lives on `lv_layer_top()`; only its compact card and ×
control are interactive, while the transparent remainder does not capture the
Wallpaper gesture arena. Sheet motion and Wallpaper `WILL_LEAVE` pause animation playback.
The active visit runtime materializes at most three uploaded surfaces. All UI
state remains pointer-free, and neither Launcher nor the popup gains access to
Provider, repository, storage or BLE internals.

The current corrective design is
[`2026-08-15-launcher-root-single-wallpaper-design.md`](../superpowers/specs/2026-08-15-launcher-root-single-wallpaper-design.md).
The older Wallpaper-root/global-settings design remains frozen historical
material and is not an active architecture contract.

## Wallpaper navigation final contract

COMMIT and STATUS cross the durable lane. Admission/status uncertainty is serialized by Controller; Task receipt truth is immutable, while projection repair is reported separately as READY or DEGRADED.

Design: [`2026-08-16-wallpaper-single-owner-navigation-design.md`](../superpowers/specs/2026-08-16-wallpaper-single-owner-navigation-design.md).

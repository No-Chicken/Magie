# main / landin-dev 混合集成设计

日期：2026-08-11
状态：已批准，执行中

## 目标

把 Kingham 在 `main` 上完成的 EEBadge V1、LVGL 9.5、主页/下拉面板和 `svc` 服务层，与 landin-dev 上的业务应用、动态壁纸、安全传输、owner rebind、测试体系和旧版 S3 板支持合并成一条可继续开发的集成线。

本次集成采用已经确认的产品决策：

- 采用混合集成，不把任一分支整侧覆盖到另一侧。
- 同时支持 EEBadge V1（16 MB、CST820）和旧版 EEBadge S3（32 MB、CST9217）。
- 主页是 UI 根页面。
- 顶部下拉打开快捷设置抽屉，主页底部上滑进入 launcher，左右滑切换统一壁纸轮播。
- 内置静态壁纸、上传静态壁纸和上传动态壁纸进入同一个轮播序列。
- 壁纸容量根据分区实际容量和可用空间动态计算；单个动画包仍限制为 5 MiB。
- NVS 只在 `app_main` 统一初始化，各模块使用独立 namespace；初始化失败时不自动擦除整块 NVS。
- 两块实体板都必须完成验证。

## Git 事实与集成约束

固定输入引用：

| 输入 | 固定提交 | 含义 |
|---|---|---|
| `origin/main` | `4607e3aed1e18c39fee147a89a2b85a9c7550782` | Kingham 最新 main，集成基线 |
| `origin/landin-dev` | `42b58821b3ab2f9824b03448c97286295c3a1f6a` | dev 汇合点，也是 main 的祖先 |
| revert | `9154b53` | 完整撤销 dev 功能导入的提交 |
| animated wallpaper | `0f5b59bfd6de6051604ea00d82417166ebcd0aed` | 动态壁纸阶段终点 |
| wallpaper rebind | `0256c02b292109ae31419ad97f32296f7e45a74a` | rebind 阶段终点 |

`origin/landin-dev` 是 `origin/main` 的祖先，main 比 dev 多 33 个提交。因此把 main 直接合入 dev 会快进且不会报告冲突，但 `9154b53` 会把 dev 的 253 个功能文件完整撤销。这是语义冲突，不是 Git 文本冲突。

集成分支从固定的 `origin/main` 创建，先反向应用 `9154b53`，再人工解决 17 个真实冲突。不得用目录级 `ours` / `theirs` 掩盖冲突，也不得在原始工作树上开发。

## 总体架构

```text
app_main
  ├─ 统一初始化 NVS / 存储 / BSP / app / UI
  ├─ board profile ──> V1 + CST820 + 16 MB
  │                  └> S3 + CST9217 + 32 MB
  ├─ application runtime
  │   ├─ weather / pomodoro / codex usage
  │   └─ wallpaper transfer / animation / rebind
  ├─ app_events（typed command / state / notification）
  ├─ svc（亮度 / 音量 / 电源等设备能力）
  └─ UI page manager
      └─ home（根）
          ├─ 顶部下拉：settings sheet
          ├─ 左右：统一 wallpaper carousel
          └─ 底部上滑：launcher -> app pages
```

依赖方向保持单向：UI 只通过 `app_events` 和 `svc` 访问业务/设备能力；业务层通过 BSP 公共接口访问硬件；`common/` 不依赖 `pages/`；板卡私有头文件不会泄漏到 UI 或业务组件。

## 冲突处理原则

| 冲突域 | 保留自 main | 保留自 dev / feature | 人工合成结果 |
|---|---|---|---|
| BSP | V1 pin map、CST820、自检、LVGL 9.5 显示路径 | S3 pin map、CST9217、诊断、动画播放接口 | Kconfig 选择 board profile，公共 BSP API 对两板一致 |
| UI 框架 | home、settings sheet、`on_notify`、pending-destroy 修复 | launcher、app registry、enter/leave 生命周期、transition guard | home 为根，launcher 和 app 页面接入同一 page manager |
| 壁纸 | 三张编译进固件的 RGB565 壁纸和主页视觉 | repository、manifest、SPIFFS、静态上传、动画播放器、BLE v2、rebind | 统一 catalog/carousel，渲染器按 media kind 分发 |
| app_events | battery/settings 通知 | typed command/state/event、校验和诊断 | 保留 typed envelope，并把 battery/settings 定义为正式消息 |
| svc | 亮度、音量、电源接口 | 业务 service/runtime | 硬件设置走 svc，业务状态走 app service + app_events |
| 配置 | LVGL 9.5、V1 16 MB 默认配置 | NimBLE、SPIFFS、S3 32 MB、测试配置 | 公共 defaults + 两个板卡 profile/分区组合 |
| 初始化 | main 的启动顺序和自检 | storage/repository/owner/rebind 初始化 | `app_main` 唯一拥有底层 init，组件只打开自己的资源 |
| 测试 | main 的两板自检目标 | dev 的 host/architecture/protocol/porting 套件 | 按阶段恢复并作为合并门禁，最后执行两板硬件矩阵 |

## 双板支持

### 板卡选择

`bsp_eebadge/Kconfig` 提供互斥 board choice。EEBadge V1 是默认值，旧版 S3 是可选值。`boards/board_select.h` 只负责选择对应 `board.h`，其余组件只 include `bsp_eebadge.h`。

每个 profile 定义：

- LCD、背光、触摸、电源和可选外设 pin。
- 触摸控制器实现与中断/复位策略。
- flash 容量及对应 partition table。
- 显示刷新、缓冲与触摸坐标能力，但不改变公共 BSP 调用方式。

驱动组件通过 Kconfig 条件依赖编译。V1 只编译 CST820，S3 只编译 CST9217，避免未选驱动仍参与链接或因引脚宏缺失而失败。

### 构建配置

公共 `sdkconfig.defaults` 保存与板卡无关的 LVGL 9.5、NimBLE、FreeRTOS、PSRAM 和应用配置；板卡文件保存 flash size、partition table、触摸/显示差异。两种配置都启用业务应用、SPIFFS 和动态壁纸能力。

构建必须是两个独立 build directory，避免一个板卡生成的 `sdkconfig` 污染另一个板卡。

## 统一初始化与持久化

`app_main` 按以下顺序初始化：

1. `nvs_flash_init()` 一次。
2. 记录 NVS 初始化结果；遇到 `ESP_ERR_NVS_NO_FREE_PAGES` 或版本不兼容时返回可诊断错误，不调用全局 `nvs_flash_erase()`。
3. 初始化选择的 BSP 和硬件自检。
4. 挂载应用存储分区。
5. 初始化 `svc`、业务 runtime、wallpaper repository/owner/rebind。
6. 初始化 app event 通道和 UI。

组件不得重复调用 `nvs_flash_init()`。namespace 按持久化所有权拆为 `svc_settings`、`wp_repo`、`wp_auth` 和应用状态；NimBLE 保持库自己的域。owner 与 rebind journal 的键同属 `wp_auth`，因为它们需要在一个事务域内恢复；每个域自带 schema version。单个记录损坏时由其拥有者返回默认值、隔离坏记录或执行 namespace 内迁移，不能擦除其他模块数据。

持久化不可用时，亮度/音量等非关键功能可以使用 RAM 默认值继续运行；owner/rebind 等安全状态读取失败必须 fail closed，并通过日志/状态事件暴露原因。

## 动态容量壁纸仓库

统一 wallpaper catalog 中的每项至少包含：

- 稳定 ID 和显示顺序。
- `BUILTIN_STATIC`、`UPLOADED_STATIC` 或 `UPLOADED_ANIMATED` media kind。
- 尺寸、编码、包长度和校验信息。
- 存储 locator；内置资源使用固件 descriptor，上传资源使用 repository key/path。
- 可用、预览中、激活、损坏等状态。

容量不是固定的 `custom_capacity=3`。repository 挂载后读取分区总量、已用量、保留水位、manifest/临时文件开销，并据此发布：

- 最大单包：5 MiB（协议和解码安全上限，不随板卡扩大）。
- 当前可接收最大字节数。
- 当前可新增条目数；它由实际剩余空间和最小条目开销计算，而不是写死成某块板的槽位数。
- 传输开始时的 reservation；写入临时文件前预留完整目标空间，commit/abort 后原子释放。

16 MB 板采用约 8 MB app + 7 MB storage，32 MB 板当前采用约 4 MB app + 27 MB storage；若混合固件超过旧版 4 MB app slot，则新增版本化的 8 MB app / 23 MB storage 布局，并把整机重刷与数据迁移作为显式升级要求。实际值以选中 partition table 为准，业务代码不能根据芯片型号硬编码。冻结的 v1/v2 Status/Capabilities 保持逐字节兼容，另用可选的加密 `Storage Info` GATT characteristic 返回运行时容量；服务端在每次 BEGIN 时重新核算。

内置壁纸不占 storage 配额，但参与同一轮播。损坏或暂时无法打开的上传项会被跳过并发布诊断状态；不会破坏当前正在显示的资源。

## 主页、Launcher 与手势

### 页面关系

`home` 是启动页之后的根页面，不因打开/关闭应用而销毁。launcher 是从 home 底部上滑进入的一级页面；从 launcher 打开具体应用时，仍遵循 build -> on_enter -> on_leave -> transition complete -> destroy 生命周期。

退出应用回到 launcher，再向下返回 home。页面切换期间屏蔽重复导航，延迟销毁只在动画完成后执行，所有 static widget 指针在 destroy 后清空。

### 手势仲裁

手势从按下开始记录，在超过阈值后按主轴锁定一次：

| 条件 | 动作 | 优先级规则 |
|---|---|---|
| 顶部区域向下 / sheet 已打开时向上 | 打开/关闭 settings sheet | sheet 打开时独占垂直手势并屏蔽轮播 |
| 底部区域向上 | 打开 launcher | 仅 home 且 sheet 关闭时有效 |
| 水平位移占优 | 前/后一张统一壁纸 | 仅 home、sheet 关闭、无页面 transition 时有效 |
| 未达到阈值或斜向不明确 | 不触发导航 | 松手后保持当前状态 |

一次手势只能产生一个动作。播放器、页面切换和 sheet 动画均使用明确的 busy/transition 状态，防止快速连续手势造成重入。

### 统一轮播与播放器

home 不直接维护三个静态 C 数组索引，而是订阅 wallpaper catalog snapshot。相邻项预取 descriptor；切换开始前先验证目标项可打开，再做 A/B 页面动画。

- 内置/上传静态项交给静态 image renderer。
- 动态项交给 bounded animation player；进入当前页后开始，离开当前页、打开 launcher 或 UI 销毁时停止并释放资源。
- 页面只消费 catalog/state，不直接调用 BLE、SPIFFS 或 owner/rebind 实现。
- wallpaper 应用仍承担上传、容量、owner/rebind 管理和详细状态展示；它与 home 共享同一业务状态源。

## app_events 与线程边界

恢复 dev 的 typed envelope、command/state ID、payload 长度校验和诊断。main 的 battery 和 settings 更新作为新的正式 state/notification 类型接入，而不是退回到单一匿名计数器。

生产者不得直接操作 LVGL。UI task 取出消息并在持有显示锁的上下文中分发给当前页面和常驻 home model。高频进度/电量状态使用可覆盖的最新值策略，控制命令和安全状态使用有界、不可静默丢弃的路径。

## 错误处理

- 任何初始化步骤记录组件名、错误码和板卡 profile。
- BSP/显示失败属于启动阻断；持久化或单个业务应用失败允许降级到 home，但必须可见且不启动依赖该资源的任务。
- wallpaper manifest、动画包和 rebind journal 均在使用前校验；错误读取不得当作“空状态”覆盖原数据。
- transfer 使用临时文件 + 校验 + 原子 commit；失败保留上一份可用壁纸。
- UI 页面 build 失败时回退到 home/launcher，不留下半注册 page 或悬挂 timer。

## 分阶段集成检查点

| 检查点 | 内容 | 必须通过的门禁 |
|---|---|---|
| I0 | 固定 refs、创建隔离分支、main 基线 | 工作树干净；main V1 baseline build 通过 |
| I1 | 反向应用 `9154b53`，解决 17 个冲突 | 恢复 dev 文件；无 unmerged path；禁止冲突标记；最小双配置 configure/build |
| I2 | 双板 BSP、LVGL 9.5、统一 NVS | V1/S3 分别编译；storage/初始化 host tests；分区边界检查 |
| I3 | 合入 `0f5b59b` 动态壁纸增量，再实现动态容量 | protocol/repository/player/Storage Info/architecture tests；两板编译 |
| I4 | 合入 `0256c02` rebind 增量 | rebind session/journal/service/worker/GATT tests；两板编译 |
| I5 | home 根、统一轮播、底部 launcher、应用生命周期 | UI host/architecture tests；手势与 transition 门禁；两板编译 |
| I6 | 完整验证与交付 | 全套自动测试、两板 clean build、两块实体板 smoke/交互测试、差异审查 |

每个检查点独立提交，失败时只修当前检查点，不把未验证的大批改动滚入下一阶段。

## 验证矩阵

自动验证至少包括：

- `esp32/tests/run-tests.ps1 -Suite all`。
- host tests：events、domain、storage、repository、transfer、animation、rebind、UI bindings。
- architecture/porting tests：分层、项目结构、GATT、协议、资源和显示性能约束。
- V1 16 MB clean configure/build。
- S3 32 MB clean configure/build。
- 检查最终固件/分区尺寸，确保 app 与 storage 不越界。

实体板验证两块板都执行：

- 启动、自检、触摸坐标、显示刷新、亮度。
- 顶部下拉/上推、左右轮播、底部上滑 launcher、应用进入/退出。
- 内置静态、上传静态、上传动态的连续轮播与重启恢复。
- 上传中断、空间不足、坏包、owner 不匹配、rebind 中断恢复。
- NVS/存储故障时不发生全局擦除，安全状态 fail closed。

## 完成条件

- main 的 V1/LVGL 9.5/home/svc 能力存在且在 V1 实机通过。
- dev 的 S3、业务应用、typed events、存储、动态壁纸、rebind 和测试体系存在且不被弱化。
- 两种板卡由明确配置选择并可从干净目录构建。
- home、launcher、settings sheet 和三类壁纸共享一致的状态与生命周期。
- 不包含未解决冲突标记、无意的整目录覆盖或全局 NVS 擦除路径。
- I0-I6 证据和已知限制写入最终交接记录。

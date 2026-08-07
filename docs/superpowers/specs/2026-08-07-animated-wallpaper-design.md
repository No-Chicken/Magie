# EEBadge 动态壁纸设计规格

**状态：** 用户已确认

**目标分支：** `feature/animated-wallpaper`

**开发基线：** `landin-dev@42b58821b3ab2f9824b03448c97286295c3a1f6a`

## 1. 目标

在现有 Wallpaper 图库中增加 GIF 动态壁纸能力。Flutter 端最终选择 GIF，
但在上传前将其转换为设备专用的 RGB565 分块差分动画包；固件不解析原始 GIF。

首版必须满足：

- 静态 Wallpaper Transfer v1、现有静态壁纸和 Owner 数据保持兼容。
- 动态壁纸与静态壁纸共用三个自定义条目及现有 FIFO 替换规则。
- 图库只显示动态壁纸首帧；点击进入全屏后才播放。
- 全屏期间无限循环；退出全屏立即停止并回到图库首帧。
- 动画最长 10 秒、最多 120 帧、名义最高 12 FPS、包大小最多 5 MiB。
- 源 GIF 由 Flutter 按比例放大、居中裁剪到 466×466，透明区域合成为黑色。
- 本次只实现固件、协议和 Flutter 交接资料，不修改 Flutter 产品代码。

## 2. 非目标

- 固件不接收或解码 PNG、JPEG、原始 GIF、视频或音频。
- 首版不在图库卡片、Launcher 或启动页播放动画。
- 不增加第四个自定义条目，不改变分区表，不擦除 NVS/SPIFFS。
- 不提供随机跳帧、倒放、播放倍速、音轨或用户可调循环次数。
- 不允许 UI、BLE 回调或业务运行时直接访问或传递动画像素。

## 3. 可验收产品行为

### 3.1 图库

- 内置静态壁纸、上传的静态壁纸和动态壁纸组成一个完整、未分页的身份集合。
- 自定义静态和动态条目合计最多三个，使用同一稳定 item ID 和 FIFO 替换规则。
- 动态条目在图库中只显示 EEPA 包首帧，不创建播放器或播放 timer。
- 左右滑动、下拉删除、空图库、长按退出和冷启动恢复沿用现有交互。
- 删除动态条目会删除 manifest 身份和对应 EEPA blob，不影响其他条目。

### 3.2 全屏

- 点击静态条目继续进入现有静态全屏预览。
- 点击动态条目时，若没有活动上传，显示首帧并启动 BSP 动画播放器。
- 动画按帧时长顺序播放，到末帧后从首帧重新开始，直至退出全屏。
- 解码暂时落后时保留当前帧；不得显示空白、旧身份或未完成帧。
- 退出全屏、离开 Wallpaper、直接退出、身份替换或销毁页面时停止播放器，
  取消迟到帧并释放所有播放器资源。
- 返回图库后仍显示首帧，不延续上次播放位置。

### 3.3 上传与播放互斥

- 活动上传期间点击动态条目时保持首帧并提示上传进行中，不启动播放。
- 动画播放期间新的 v1/v2 `BEGIN` 返回 `BUSY`。
- `QUERY` 和 `ABORT` 仍按当前协议状态工作。
- 播放停止后立即恢复接受上传。
- 点击动态条目先通过强类型 `app_events` 命令请求播放许可；Wallpaper task 仅在传输
  空闲时发布带 sequence 的许可状态，Controller 收到匹配许可后才调用 BSP。
- 退出全屏会停止 BSP 并发送停止命令；`CLOSE_APP` 和 task session 关闭也必须清除
  播放门禁，防止 UI 异常退出后永久返回 `BUSY`。

### 3.4 失败降级

- 播放器创建失败、PSRAM 不足、Flash I/O 失败、帧 CRC 错误或格式错误时，
  停止动画、保留首帧并显示轻量错误提示。
- 播放失败不删除已提交条目，不影响静态壁纸，也不重启设备。
- 离开并重新进入全屏是唯一自动重试入口。
- 失败条目仍可从图库删除。

## 4. 架构

### 4.1 新的格式叶子组件

新增无硬件依赖的动画格式叶子组件。它只负责：

- EEPA 包头和帧目录解析；
- 整数、范围、排序和规范编码校验；
- PackBits 风格 RGB565 RLE 解码；
- 将关键帧或差分帧解码到调用方提供的完整帧缓冲；
- 计算并验证解码后整帧 CRC32。

该组件不分配大块内存，不访问 BLE、Flash、LVGL、BSP 或业务状态。传输提交校验和
BSP 播放器使用同一实现，避免出现两套格式解释。

### 4.2 上传数据流

```text
Flutter EEPA package
  -> Wallpaper BLE v2 callback
  -> bounded callback queue
  -> Wallpaper I/O worker
  -> staging blob + SHA-256
  -> full EEPA decode validation
  -> repository manifest/blob commit
  -> typed app_events metadata
```

BLE 回调仍只做零等待有界复制。Flash 写入、SHA-256、EEPA 完整校验和 repository
提交仍由 Wallpaper I/O worker 完成。

### 4.3 显示数据流

```text
Gallery Controller
  -> public BSP animation-cover API
  -> read-only storage
  -> borrowed first-frame descriptor
  -> View

Fullscreen Controller
  -> public BSP animation-player API
  -> bounded BSP decode task
  -> read-only storage + EEPA decoder
  -> fixed PSRAM frame slots
  -> Controller polling in LVGL context
  -> borrowed descriptor -> View
```

BSP 解码任务不调用 LVGL。Controller 只在 LVGL 上下文取得已就绪描述符并通知 View。
View 不读取 blob key、不解释 EEPA、不访问存储，也不拥有像素缓冲。

### 4.4 帧所有权

- 播放器固定分配三个 434,312 字节 PSRAM RGB565 帧槽：展示、就绪和解码。
- 解码任务只能写入解码槽；已发布槽在 Controller/View 释放前不可复用。
- 每个帧通知携带播放器 generation 和单调递增 frame sequence。
- View 完成替换帧绘制后，Controller 才释放上一借用槽。
- 停止播放器会推进 generation；旧 generation 的回调和帧一律丢弃。
- 停止操作异步完成，UI 不等待 Flash 或任务退出；最终资源由 BSP 在 worker
  确认停止后释放。

### 4.5 架构文档变更

长期架构文档增加唯一合法只读边：

```text
Wallpaper Controller -> public BSP animation API -> read-only storage
```

该例外只允许首帧读取和全屏播放。以下边仍永久禁止：

```text
ui -> app/provider/service/storage
app -> bsp_eebadge
BLE callback -> LVGL or Flash
View -> protocol/repository/storage
task_runtime -> animation bytes or image pixels
```

## 5. EEPaki Animation Package v1

### 5.1 通用规则

- 魔数：ASCII `EEPA`。
- 多字节整数：无符号 little-endian。
- 像素：RGB565 little-endian，466×466，行优先、自上而下、自左向右。
- 图块：16×16；右侧和底部边缘图块使用实际尺寸；网格为 30×30，共 900 个索引。
- 图块索引：`tile_y * 30 + tile_x`，范围 0..899。
- 帧数：2..120。
- 包长度：不超过 5,242,880 字节。
- 时间单位：1 tick = 1/1200 秒。
- 单帧时长：至少 100 ticks；总时长不超过 12,000 ticks。
- 首帧必须是完整关键帧；后续帧是相对前一完整解码帧的差分。
- 未使用字段和 flag 必须为零；解析器拒绝截断和尾随数据。
- 本文所有 CRC32 均使用与 Wallpaper Transfer v1 相同的 CRC-32/ISO-HDLC 参数。

时间刻度使 120 帧、每帧 100 ticks 精确等于 10 秒和 12 FPS。Flutter 必须将原 GIF
时长重采样到该刻度，并合并过短帧。

### 5.2 固定 64 字节包头

| Offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPA` |
| 4 | 1 | format version | `1` |
| 5 | 1 | pixel format | `1` = RGB565_LE |
| 6 | 1 | tile width | `16` |
| 7 | 1 | tile height | `16` |
| 8 | 2 | width | `466` |
| 10 | 2 | height | `466` |
| 12 | 2 | frame count | 2..120 |
| 14 | 2 | directory entry size | `20` |
| 16 | 4 | total duration ticks | sum of frame durations, <=12,000 |
| 20 | 4 | directory offset | `64` |
| 24 | 4 | payload offset | `64 + frame_count * 20` |
| 28 | 4 | total length | exact package length, <=5 MiB |
| 32 | 4 | flags | `0` |
| 36 | 4 | header CRC32 | CRC32 of bytes 0..35 |
| 40 | 24 | reserved | all zero |

### 5.3 20 字节帧目录项

| Offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 4 | record offset | within payload, four-byte aligned |
| 4 | 4 | record length | nonzero, exact record extent |
| 8 | 2 | duration ticks | >=100 |
| 10 | 2 | flags | bit 0 = keyframe; other bits zero |
| 12 | 2 | changed tile count | keyframe=900; delta=1..900 |
| 14 | 2 | reserved | zero |
| 16 | 4 | decoded-frame CRC32 | complete 434,312-byte resultant frame |

目录项按记录 offset 严格递增、互不重叠并完整覆盖 payload；记录之间仅允许最多三个
零值对齐字节。只有第 0 帧可设置 keyframe，且必须设置；其他帧不得设置。

### 5.4 图块记录与 RLE

每个帧 record 由 `changed_tile_count` 个图块记录连续组成：

| Offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 2 | tile index | 0..899，帧内严格递增 |
| 2 | 1 | codec | `1` = RGB565 PackBits |
| 3 | 1 | reserved | zero |
| 4 | 2 | decoded pixel count | 必须等于该边缘/普通图块实际像素数 |
| 6 | 2 | encoded length | 后续 RLE 字节数，非零 |
| 8 | N | encoded bytes | 恰好 N 字节 |

RLE 控制字节定义：

- `0x00..0x7F`：原样串，像素数为 `control + 1`，随后是对应数量的 little-endian
  RGB565 像素。
- `0x80..0xFF`：重复串，像素数为 `(control & 0x7F) + 1`，随后是一个
  little-endian RGB565 像素。

每个图块的输入必须被完全消费，输出必须恰好等于声明像素数。关键帧必须按顺序包含
全部 900 个图块。差分帧先复制前一完整帧，再覆盖声明的变化图块。
Flutter 必须把与前一帧像素完全相同的帧合并到前一帧时长中，因此 EEPA 不编码
零图块的空操作帧。

## 6. Wallpaper Transfer v2

### 6.1 兼容与发现

- 现有 Service、Control、Data、Status、Device Info UUID 保持不变。
- Device Info 值继续精确为 `EEPaki Wallpaper Transfer v1`，避免破坏旧客户端。
- 新增 `Capabilities` characteristic：
  `A7E50005-7D3B-4F62-8A71-42E0C6B2E001`，Read，encrypted + MITM。
- 初始 Status 仍是 v1 READY。v2 客户端读取 Capabilities 后发送 v2 QUERY；设备随后
  返回 v2 READY，并在该 v2 会话中编码 v2 Status。
- Wallpaper 关闭或重新打开后恢复初始 v1 READY。

### 6.2 32 字节 Capabilities

| Offset | Size | Field | Value |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPC` |
| 4 | 1 | schema version | `1` |
| 5 | 1 | transfer versions | bit0=v1, bit1=v2 |
| 6 | 1 | media kinds | bit0=static, bit1=EEPA animation |
| 7 | 1 | pixel format | `1` = RGB565_LE |
| 8 | 2 | width | `466` |
| 10 | 2 | height | `466` |
| 12 | 4 | max animation bytes | `5,242,880` |
| 16 | 2 | max frames | `120` |
| 18 | 2 | max nominal FPS | `12` |
| 20 | 4 | max duration ticks | `12,000` |
| 24 | 1 | tile width | `16` |
| 25 | 1 | tile height | `16` |
| 26 | 1 | EEPA version | `1` |
| 27 | 1 | flags | `0` |
| 28 | 4 | CRC32 | CRC32 of bytes 0..27 |

### 6.3 v2 公共头与 opcode

v2 复用 v1 的 12 字节公共头和 opcode 数值，只把 `version` 设为 `2`。
`DATA/QUERY/COMMIT/ABORT` 负载、窗口流控、精确重复 DATA、五分钟恢复和 Owner
安全规则与 v1 相同。解码器按版本分派，不能放宽 v1 的任何校验。

### 6.4 v2 BEGIN payload

| Payload offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 2 | width | `466` |
| 2 | 2 | height | `466` |
| 4 | 1 | pixel format | `1` |
| 5 | 1 | media kind | `2` = EEPA animation |
| 6 | 1 | name length | 0..63 UTF-8 bytes |
| 7 | 1 | reserved | zero |
| 8 | 4 | total length | exact EEPA length, <=5 MiB |
| 12 | 2 | frame count | 2..120 |
| 14 | 1 | package version | `1` |
| 15 | 1 | reserved | zero |
| 16 | 4 | total duration ticks | <=12,000 |
| 20 | 1 | tile width | `16` |
| 21 | 1 | tile height | `16` |
| 22 | 2 | reserved | zero |
| 24 | 32 | SHA-256 | complete EEPA package |
| 56 | name length | name | UTF-8, no terminator |

payload length 必须恰好为 `56 + name_length`。COMMIT 前，BEGIN 元数据必须与包头一致。

### 6.5 v2 Status 与错误

v2 Status 保持 v1 的 20 字节 payload 和 32 字节总长度，公共头 version 为 `2`。
既有错误码保持原值，新增：

| Value | Name | Meaning |
| ---: | --- | --- |
| `0x000F` | UNSUPPORTED_MEDIA | media/package kind unsupported |
| `0x0010` | INVALID_ANIMATION | EEPA structure, RLE or frame CRC invalid |
| `0x0011` | RESOURCE_LIMIT | size, frame, duration or playback budget exceeded |

`APP_UI_WALLPAPER_ERROR_DELETE_FAILED` 是 UI 本地错误，不是 wire error。它当前使用的
`0x000F` 必须随 `APP_UI_MSG_VERSION` 升级迁移到本地区间 `0x8001`；播放不可用使用
`0x8002`。wire 的 `0x000F..0x0011` 必须无歧义映射为上述三个 v2 错误。

任何协议或播放错误都不得删除已提交条目。

## 7. Repository 与状态迁移

- manifest 升级为 v2，每项增加 `media_kind`、`package_version`、`frame_count` 和
  `duration_ticks`；现有 byte length、SHA-256、title 和 blob key 继续保留。
- v1 manifest 必须继续可解码，并在内存中规范化为静态条目：media kind=static、
  package version=0、frame count=1、duration=0。
- recovery 在 v1/v2 双槽中按现有 generation 和 CRC 规则选择最新有效记录。
- 首次成功 repository 变更时写出 v2 manifest；升级本身不得先破坏两个旧槽。
- 静态 blob 仍要求恰好 434,312 字节；动画 blob 使用 EEPA 长度和 digest。
- app_events 只增加值类型媒体元数据，不传递包字节、帧像素或拥有指针。
- 冷启动对动画条目检查 manifest、blob 存在、长度和 EEPA 包头。完整逐帧校验仅在
  COMMIT 和实际播放时执行，避免启动阶段读取最多 5 MiB 的全部内容。

## 8. 播放调度与资源边界

- Controller 使用单调时钟累计 `duration_ticks`，通过有余数的 1200 Hz 到微秒换算
  避免循环漂移。
- LVGL poll timer 只取得已就绪帧，不执行 Flash I/O 或 RLE 解码。
- worker 顺序预取下一帧；无法按 deadline 准备时保持当前帧，并增加 underrun 计数。
- 不为追赶时间跳过依赖帧。下一帧准备后从实际呈现时间继续调度。
- 播放器记录 start failure、Flash read failure、decode/CRC failure、underrun、stale
  generation 和 late-frame drop 诊断计数。
- 首帧、帧目录缓存、三个帧槽和 task stack 必须全部有明确上限；不得按帧数分配数组
  之外的无界内存。

## 9. Flutter 交接契约

Flutter 同事负责：

1. 解码 GIF disposal、局部帧和透明规则，形成完整 RGBA 时间序列。
2. 将透明区域合成为黑色。
3. 按比例放大并居中裁剪，再缩放到 466×466。
4. 将帧时间重采样为 1200 Hz ticks，合并小于 100 ticks 的帧，裁剪到 12,000 ticks。
5. 转换为 RGB565_LE，计算 16×16 图块差分并进行 EEPA RLE 编码。
6. 若仍超过 120 帧或 5 MiB，继续有提示地降帧/缩短；无法满足时在上传前拒绝。
7. 读取 Capabilities，完成 MITM Owner 配对，发送 v2 QUERY/BEGIN/DATA/COMMIT。
8. 遵守 MTU、logical window、精确重复 DATA、QUERY 恢复和稳定错误交互。

固件交付必须包含：

- `docs/protocols/wallpaper-transfer-v2.md`；
- `docs/protocols/wallpaper-animation-package-v1.md`；
- Flutter 交互与错误处理交接文档；
- Capabilities、v2 协议和 EEPA 的黄金字节向量；
- 有效及各类无效 EEPA fixture；
- 一份非产品 conformance 工具，用于生成/检查 fixture 和验证固件传输，不包含
  Flutter 产品 UI。

## 10. 测试策略

### 10.1 主机和架构测试

- EEPA 包头、目录、RLE、边缘图块、关键帧、差分帧和 frame CRC 黄金测试。
- 截断、尾随、溢出、错位、重叠、重复/乱序图块、非法 RLE、非法时长和资源超限。
- Wallpaper v1 全部现有黄金向量逐字节保持不变。
- v2 Capabilities、BEGIN/DATA/QUERY/COMMIT/ABORT、重复 DATA、恢复和错误黄金向量。
- manifest v1/v2 双槽选择、迁移、混合媒体 FIFO、中断提交、孤儿 blob 和 staging 清理。
- 图库首帧、全屏启动/停止、循环、欠载、失败降级、generation fence 和重复进入退出。
- 架构门禁覆盖新增组件依赖、LVGL 所有权、像素所有权和禁止边。
- 执行 `tests/run-tests.ps1 -Suite all` 和锁定 ESP-IDF 5.5.4 clean build。

### 10.2 实机验收

- 只使用 manifest 绑定的非擦除烧录；保留现有 NVS/SPIFFS、Owner 和静态壁纸。
- 现有 Flutter v1 静态上传、显示、删除和重启恢复继续通过。
- conformance 工具上传代表性 EEPA：图库首帧正确，全屏按时序播放并至少循环两轮。
- 验证上传期间禁止启动播放、播放期间 BEGIN 返回 BUSY、五分钟内断线恢复。
- 验证左右滑动、点击、全屏退出、删除、长按退出、冷重启和断电上电。
- 连续五次进入/退出动态全屏，无 task、timer、descriptor 或 PSRAM 泄漏。
- 代表性 12 FPS fixture 无持续 underrun；偶发 underrun 保持当前有效帧。
- 466×466 圆屏无越界、蓝屏、回闪、纯色卡死、触摸失效或文字重叠。

## 11. 完成条件

- 所有确认的产品行为、协议、容器、恢复和错误边界均有自动测试。
- v1 静态协议和既有用户数据保持兼容。
- 新协议和 Flutter 交接资料无未决字段、占位符或模糊大小端规则。
- clean build、非擦除实机烧录和上述实机验收通过。
- 提交、推送和远端集成继续遵守 handover：不得直接推送或合并到 `main`，推送前需
  用户明确确认。

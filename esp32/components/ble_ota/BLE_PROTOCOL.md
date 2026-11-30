# BLE OTA 协议规范

本文档描述 Magie ESP32 固件与客户端（PC 工具）之间的蓝牙 OTA 通信协议。

## 概述

**传输通道**：一条 BLE GATT service，支持**三类 sink 分流**：
- `target = 0` (TARGET_APP)：固件升级，写入 `ota_N` 分区
- `target = 1` (TARGET_ASSET)：素材传输，写入 `storage` 分区
- `target = 2` (TARGET_PACKAGE)：TinyRT 应用包，先经管理通道 PREPARE，再 START；目录提交后 QUERY 确认。

客户端通过 START 命令里的 `target` 字段选择接收方，协议层（`ble_ota.c`）根据 target 将字节路由到对应的 sink 回调。

**设计原则**：
- LE Secure Connections + MITM + 单个持久绑定；首次由用户在设备物理开放配对，输入设备显示的六位数字。所有写入均需认证，固件另做签名校验。
- 块级 CRC 校验 + 自动重传：每 32 KB 块对账一次，失败时原样重传该块（最多 5 次）
- 流控：write command 连续灌入，块结束时 VERIFY 对账，块与块之间无等待
- 原子性：START 到 FINISH 之间断连会让设备自动 abort，已提交的素材不受影响
- 固件和素材在 START 成功后，如果连续 45 秒没有推进当前块或成功提交非空块，设备会中止接收。等待连接期间没有此期限。超时后可从设备接收页重试并重新发送 START。

---

## GATT Service 定义

**Service UUID**: `5377e411-0c9d-42a7-194b-5e8c71d23a6f`

| Characteristic UUID | 属性 | 用途 |
|---|---|---|
| `5377e412-...` (CTRL) | Write, Notify | 命令通道：START/FINISH/ABORT/VERIFY/ERASE；ACK 从这里 notify 回来 |
| `5377e413-...` (DATA) | Write, Write Without Response | 传输数据块时使用无响应写，完成后用 CTRL 的 VERIFY 校验 |
| `5377e414-...` (MGMT) | Write, Notify | TinyRT 管理请求与回复，见 [TinyRT 管理协议 v1](#tinyrt-管理协议-v1) |

输入客户端也按广播 UUID `5377e411-...` 发现吧唧。连接后查找独立的输入服务 `5377e415-...`，通过 RX `5377e416-...` 写入（Write 或 Write Without Response），订阅 TX `5377e417-...` 的通知。固件只在前台轻应用打开输入窗口后接收已绑定、已认证对端的输入帧。握手和文本字段格式见 [acc_proto 协议](../acc_proto/PROTOCOL.md#ble-gatt-传输)。

输入窗口与固件升级、图传和应用安装互斥。输入期间，传输 START 返回 `ESP_ERR_NOT_SUPPORTED`，TinyRT 管理请求返回 `BUSY`。轻应用可调用 `link_close()` 释放窗口，退出应用也会释放。窗口等待认证连接 120 秒后自动关闭，已认证连接断开后重新计时。

### MTU 协商

固件首选 ATT MTU 为 517 字节，实际值由连接双方协商。PC 工具向 DATA 特征写入时默认每片 480 字节，并按该特征的无响应写入上限收紧。外部输入服务独立按帧收发，要求 ATT MTU 至少为 67。

---

## 命令格式（CTRL 特征）

所有命令都是**小端字节序**。

### 1. START (0x01)

开始一次传输，声明总长度和 target。

**格式**：
```
[opcode: u8] [total_len: u32] [target: u8]?
```

- `opcode = 0x01`
- `total_len`：声明的总字节数（含信封，见下文 EENV）
  - `0` 表示长度未知（固件 sink 支持，素材 sink **不支持**，会返回 `ESP_ERR_INVALID_SIZE`）
- `target`（可选）：
  - 省略 = `0` (TARGET_APP)：刷固件
  - `1` (TARGET_ASSET)：传素材
  - `2` (TARGET_PACKAGE)：传 TinyRT 应用包，先通过管理通道 PREPARE

**ACK 返回**：
```
[opcode: u8] [ok: u8] [err: u16] [received: u32]
```
- `ok = 1`：接受，可以开始灌 DATA
- `ok = 0`：拒绝，`err` 是 `esp_err_t` 错误码（小端 u16）

**常见错误码**：
- `0x0101` (ESP_ERR_NO_MEM)：`storage` 分区放不下了
- `0x0106` (ESP_ERR_NOT_SUPPORTED)：设备固件太旧，不认识这个 target
- `0x0102` (ESP_ERR_INVALID_ARG)：素材传输时，信封格式不对（见下文 EENV）
- `0x0104` (ESP_ERR_INVALID_SIZE)：素材传输时，声明长度为 0（不支持流式未知长度）

---

### 2. DATA 灌入（DATA 特征）

START 成功后，往 DATA 特征连续写入 write command（不等响应）。

**分块**：
- 逻辑块大小：32 KB（`BLE_OTA_CHUNK_SIZE`）
- 物理分片大小：≤ `MTU - 3`（通常 480 字节）
- 一个逻辑块 = 多个物理分片，连续灌入，块结束后 VERIFY 对账

**流控**：块级。灌完一个块后发 VERIFY，ACK 回来且成功后才能灌下一个块。块内的多个分片之间**无等待**。

---

### 3. VERIFY (0x04)

对账刚灌完的那一个块。

**格式**：
```
[opcode: u8] [block_len: u32] [crc32: u32]
```

- `opcode = 0x04`
- `block_len`：本块实际字节数（最后一块可能不到 32 KB）
- `crc32`：本块的 CRC-32/ISO-HDLC（`zlib.crc32` / `esp_rom_crc32_le` 同算法）

**ACK 返回**：
- `ok = 1`：长度和 CRC 都对，设备已将这块落 flash，`received` 递增
- `ok = 0`：不符，设备**未**落盘，状态不变，APP 需重传该块
  - `0x0104` (ESP_ERR_INVALID_SIZE)：长度不符（丢包）
  - `0x0109` (ESP_ERR_INVALID_CRC)：CRC 不符（内容/顺序错误，罕见）

**重传策略**：
- 同一块失败后，原样再灌一遍（设备状态已回退，不需要额外复位命令）
- 最多重传 5 次，仍失败则放弃整个传输（建议 APP 降低分片大小或提示用户靠近设备）

---

### 4. FINISH (0x02)

提交本次传输。

**格式**：
```
[opcode: u8]
```

- `opcode = 0x02`

**ACK 返回**：
- `ok = 1`：成功
  - **固件**：签名校验通过，启动分区已切换，下次重启进新固件
  - **素材**：目录表已更新并落 flash，新素材立刻可见（不用重启）
- `ok = 0`：失败，`err` 是原因码
  - **固件** `0x1503`（`ESP_ERR_OTA_VALIDATE_FAILED`）：镜像格式、完整性或签名校验失败
  - **素材** `0x0103` (ESP_ERR_INVALID_STATE)：信封没收满就 FINISH，或状态不对

**超时**：FINISH 的 ACK 最长等 30 秒，包含固件镜像摘要和 RSA-3072 验签所需的时间。

---

### 5. ABORT (0x03)

主动放弃本次传输。

**格式**：
```
[opcode: u8]
```

- `opcode = 0x03`

**行为**：
- 设备结束传输会话，已写入的临时数据作废
- **固件**：调 `esp_ota_abort()` 释放会话，保留原启动选择
- **素材**：目录表不变，flash 上留下一段没人引用的字节（下次传输会覆盖）

**主动 ABORT 场景**：
设备检测到异常（如 CRC 连续失败、写 flash 出错）时会主动推一条 ABORT 的 ACK（`ok = 0`），APP 收到后应停止传输。

---

### 6. ERASE (0x05)

清空一个 target 的存储。**在传输之外**，不涉及 START/FINISH。

**格式**：
```
[opcode: u8] [target: u8]
```

- `opcode = 0x05`
- `target`：
  - `0` (TARGET_APP)：固件 sink **不支持**，返回 `ESP_ERR_NOT_SUPPORTED`（擦 app 分区 = 变砖）
  - `1` (TARGET_ASSET)：清空 `storage` 分区的素材目录（扇区 0），不动已写入的 bank 字节

**ACK 返回**：
- `ok = 1`：已清空，目录归零
- `ok = 0`：
  - `0x0103` (ESP_ERR_INVALID_STATE)：传输进行中，先 ABORT
  - `0x0106` (ESP_ERR_NOT_SUPPORTED)：该 target 的 sink 没有实现 `erase_all` 回调

**使用场景**：客户端在上传新素材集之前先 ERASE，然后在**同一次连接里**传完所有新素材，避免中途断连留下「既没有旧素材也没有新素材」的半吊子状态。

---

## ACK 格式（CTRL Notify）

所有命令的响应都是同一个格式：

```
[opcode: u8] [ok: u8] [err: u16] [received: u32]
```

- `opcode`：对应的命令 opcode（APP 据此匹配是哪条命令的回应）
- `ok`：`1` = 成功，`0` = 失败
- `err`：失败时的 `esp_err_t` 错误码（小端 u16），成功时为 `0x0000`
- `received`：设备已校验并落 flash 的**总字节数**（重传时 APP 据此判断从哪里继续）

**超时**：默认 30 秒。FINISH 需要较长时间（签名校验），其他命令通常几毫秒内返回。

---

## 素材传输特有格式

### EENV 信封（64 字节）

素材传输时，APP 在 EEGF bank 字节之前先发一段 64 字节的信封，告诉设备「这是什么素材、叫什么名字」。

**布局**（小端）：
```
offset  0   magic      u32   0x564e4545 ("EENV" 小端)
        4   kind       u8    1 = 静态图 (ASSET_KIND_IMAGE)
                             2 = 动画 (ASSET_KIND_ANIM)
        5   pad        u8[3]
        8   name       char[48]   UTF-8，末尾补 \0
       56   pad        u8[8]
```

**校验规则**：
- `magic` 必须是 `0x564e4545`，否则 `ESP_ERR_INVALID_ARG`
- `kind` 必须是 `1` 或 `2`，否则 `ESP_ERR_INVALID_ARG`
- `name` 最多 47 字节 UTF-8（第 48 字节强制置 `\0`），可以包含中文

**信封 + bank 的总长度** = START 里声明的 `total_len`。设备会从流里剥掉前 64 字节，剩下的才写进 `storage` 分区。

**固定 64 字节的理由**：让后面的 bank 起始偏移也落在 64 的倍数上，和 `asset_store` 里 bank 之间的对齐粒度一致，读取时不用额外换算。

---

### EEGF Bank 格式

**设备不校验 bank 内容**。APP 负责编码（需要 PIL 或等价库，设备没有），设备只管存储。bank 格式错误的结果是播放时画占位图，不是传输失败。

**Magic**：`EEGF`（0x46474545 小端），但设备不检查。APP 在传输前自己验一下，避免传错了文件浪费 70 秒。

**推荐编码工具**：`tools/internal/bank_from_file.py`（需要 PIL）。

---

## 传输速率与块大小

**历史实测数据**（ESP32-S3 240 MHz，客户端为 Windows 11 + bleak）：
- 1.38 MB 固件：36.2 秒（38.1 KB/s）
- 546 KiB 素材：38.9 KB/s
- 81 KB 素材：48.1 KB/s

**小载荷更快的原因**：固定开销（连接建立、MTU 协商、块 VERIFY 往返）在小载荷上摊得少。

**优化建议**：
- 分片大小（`chunk_size`）按 MTU 收紧到 `MTU - 3`，默认 480 字节宽裕
- 丢包严重时降低 `chunk_size` 到 244 字节（减少单次丢失的字节数）
- 逻辑块大小（32 KB）**不可调**：设备侧缓冲就这么大

---

## 安全模型

### 固件升级

BLE 传输要求绑定设备通过认证。收到固件后，`esp_ota_end()` 使用运行中应用签名块里的公钥验证新镜像。镜像验证失败时返回 `ESP_ERR_OTA_VALIDATE_FAILED`，保留原启动选择。验证成功后设置新启动槽，设备重启后进入新固件。新固件在确认启动前再次重启时，bootloader 尝试回退到可用镜像。

---

### 素材传输

BLE 素材传输也要求绑定设备通过认证。素材入库不做固件签名校验，EEGF 解码发生在播放时。目录表容纳 16 项，写满后返回 `ESP_ERR_NOT_FINISHED`。

---

## 错误码速查表

| 错误码 | 名称 | 出现场景 |
|---|---|---|
| `0x0101` | ESP_ERR_NO_MEM | START 时 storage 分区放不下声明长度 |
| `0x0102` | ESP_ERR_INVALID_ARG | 素材信封 magic 或 kind 不对 |
| `0x0103` | ESP_ERR_INVALID_STATE | 信封没收满就 FINISH，或 ERASE 撞上进行中的传输 |
| `0x0104` | ESP_ERR_INVALID_SIZE | VERIFY 时长度不符（丢包），或声明长度和实际写入不符 |
| `0x0105` | ESP_ERR_NOT_FOUND | 设备找不到 storage 分区（分区表配置问题） |
| `0x0106` | ESP_ERR_NOT_SUPPORTED | 旧固件不认识 target，或该 target 没有 erase_all |
| `0x0109` | ESP_ERR_INVALID_CRC | VERIFY 时 CRC 不符（罕见，内容或顺序错误） |
| `0x010c` | ESP_ERR_NOT_FINISHED | slot 表满了（16 个上限），空间可能还富裕 |
| `0x1502` | ESP_ERR_OTA_SELECT_INFO_INVALID | OTA 启动选择信息无效 |
| `0x1503` | ESP_ERR_OTA_VALIDATE_FAILED | 固件镜像或签名校验失败 |

---

## 协议演进记录

| 版本 | 日期 | 变更 |
|---|---|---|
| v1.0 | 2026-08 | 初版：START/FINISH/ABORT/VERIFY + 双 sink (APP/ASSET) |
| v1.1 | 2026-08 | 新增 ERASE 命令 (0x05)，支持素材目录清空 |

---

## 参考实现

### 设备侧（ESP32）

- **协议层**：`components/ble_ota/ble_ota.c`
- **固件 sink**：`components/svc/transfer/svc_ota.c`（调 `esp_ota_*` API）
- **素材 sink**：`components/svc/transfer/svc_assets.c`（写 `storage` 分区 + 维护 EEAS 目录）

### 手机侧（Python 参考）

- **协议层**：`tools/internal/ble_ota_proto.py`（`bleak` 库）
- **固件推送**：`tools/internal/ota_push.py`
- **素材推送**：`tools/internal/assets_push.py`（支持 ERASE + 多文件原子上传）
- **素材编码**：`tools/internal/bank_from_file.py`（PNG/GIF → EEGF bank）

---

## 常见问题

### Q: 为什么 target 是可选字段，而不是统一带上？

**A**: 为了**向后兼容**。旧固件（不认识 target）收到 6 字节的 START（带 target = 0）会因为长度不符拒绝，把升级路径堵死。省略 target 时默认 = 0（TARGET_APP），所以「用新脚本刷旧固件」这条路仍然通。

---

### Q: 为什么素材不走第二个 BLE service？

**A**: 省一套状态机。ERASE / START / FINISH / ABORT 的语义完全一样，只是字节去向不同。复用同一个通道只需要加一个路由字段（target），而开第二个 service 要重复整套命令处理逻辑。

---

### Q: 断连后设备状态是什么？

**A**: 
- **传输进行中断连**：NimBLE 的 GAP disconnect 回调触发 `xfer_abort()`，设备回到 WAITING 状态，已收到的字节作废
- **FINISH 成功后断连**：
  - 固件：启动分区已切换，状态 = SUCCESS，断连不影响
  - 素材：目录表已落 flash，新素材立刻可见，断连不影响

---

### Q: 为什么 VERIFY 的超时这么长（30 秒）？

**A**: 给 FINISH 留的余量。FINISH 那条 ACK 要等 `esp_ota_end()` 完成镜像摘要与签名校验，所以所有命令用同一个超时上限。实际上 VERIFY 的 ACK 通常几毫秒就回来。

---

### Q: 重传 5 次还失败怎么办？

**A**: 脚本退出并提示用户「降低分片大小（`--chunk 244`）或靠近设备」。连续 5 次都对不上通常不是偶发丢包（那个重传 1-2 次就能过），而是 MTU 报得比实际能发的大、或环境干扰太强。

---

## 修改本协议时的注意事项

1. **`ble_ota.h` 里的常量必须与 `ble_ota_proto.py` 逐字节一致**，否则 START 就会失败
2. **信封格式（EENV）必须与 `svc_assets.c` 和 `assets_push.py` 对齐**
3. **新增命令时，`OP_NAMES` 字典（`ble_ota_proto.py`）要同步更新**，方便调试日志可读
4. **错误码用 IDF 标准的 `esp_err_t`**（`esp_err.h`），不要自造，PC 侧用 `0x01xx` 形式打印
5. **目录表格式（EEAS）改动时，同步更新 `tools/internal/flash_assets.py` 和本文档**

---

**文档维护**：协议变更时同步更新本文档的「协议演进记录」和相关章节。


## TinyRT 管理协议 v1

新增 `5377e414-0c9d-42a7-194b-5e8c71d23a6f`，Write + Notify。
CTRL/DATA 的旧字节格式保留；所有 target 同受绑定门禁约束。
逻辑消息最大 256 字节，10 字节头加最多 10 字节数据，每帧不超过 20 字节，默认 MTU 23 可用。
头依次为 `0xA7, version=1, opcode:u8, flags:u8, request_id:u16LE, total:u16LE, offset:u16LE`。
flags 请求为 0、回复为 1；request_id 非零。严格顺序重组，不接受超长、跳偏移、消息身份改变或未知 flags；未完成消息超时 5 秒，断连清空。每次仅一个管理请求。
回复逻辑负载以 `status:u16LE` 开头，0 成功；1..10 使用 TinyRT store 状态，0xff01 为无处理器，0xff02 为处理器回复超限。

| opcode | 请求负载 | 成功回复（不含 status） |
|---|---|---|
| 0x10 HELLO | 空 | abi:u16, max_package:u32, max_apps:u8, flags:u8 |
| 0x11 LIST | 空 | count:u8 + count 个 info72 |
| 0x12 QUERY | identity68 | info72 |
| 0x13 PREPARE | info72 | 本地接收窗口为空；只读管理模式为8字节待确认凭据 |
| 0x14 UNINSTALL | identity68 | 本地接收窗口为空；只读管理/远程安装窗口为8字节待确认凭据 |
| 0x15 LAUNCH | identity68 | 空 |
| 0x16 STOP | 空 | 空 |
| 0x17 LIST_QUARANTINED | 空 | count:u8 + count 个 info72；旧列表最多 2 项 |
| 0x18 LIST_PAGE | kind:u8, offset:u8, generation:u64LE | generation:u64LE, total:u8, offset:u8, count:u8 + 最多 3 个 info72 |
| 0x19 STORAGE | 空 | 92 字节 schema1，见下表 |
| 0x1A APP_INFO | schema:u16LE=1 + identity68 | 248字节格式1元数据 |
| 0x1B RUNTIME_INFO | 空 | 136字节运行时能力 |
| 0x1C APP_COVER | identity68 + offset:u32LE + count:u16LE | 48字节头 + 最多206字节数据 |
| 0x1D MOBILE_STATUS | token:u32LE | 12字节确认状态 |

identity68 是 `app_id[32]`（1..31 个 `[a-z0-9._-]`，NUL+零填充）、`version:u32LE`、整包 SHA-256[32]；info72 再追加 `package_size:u32LE`。
0x1F LAST_CRASH 使用空请求，读取本次开机最近一次失败的应用回调；尚无记录返回 NOT_FOUND。回复含 schema、阶段、原因长度、函数索引、PC、68 字节包身份和原因文本。函数索引和 PC 的未知值为 0xffffffff。布局见 `tinyrt/contracts/wire-v1.json`。

HELLO flags bit0 安装、bit1 运行、bit2 已绑定、bit3 隔离目录、bit4 分页目录、bit5 STORAGE、bit6 APP_INFO/RUNTIME_INFO、bit7 封面读取/设备确认。当前 max_apps=16，max_package 为包库数据区（`MAGIE_PACKAGE_BYTES` 减 8192 字节，S31 V2 为 4055040）；旧 LIST/QUARANTINED 超过 2 项返回 NO_SPACE，不能截断后宣称完整。UNINSTALL/LAUNCH 也检查完整身份，过期客户端不能操作新版本；卸载清理该应用 KV，失败重装仍必须先清旧 KV。
PREPARE 只保存本连接期望身份；START target2 才开始事务。设备服务负责 BUSY、停止前台应用和最终完整校验。

手机不能将 FINISH 通知等同于安装结果：始终 QUERY 完整身份。CTRL 超时先断连再查询，不在旧连接盲重发 VERIFY。未提交传输最多从头重试一次；业务拒绝不自动重传；断连后不支持字节续传。已提交身份可通过新连接和重启后查询确认。

PC 工具：`tools/internal/tinyrt_push.py`，共享 Python 协议：`esp32/tinyrt-sdk/protocol/client.py`。客户端默认 20 字节分片，较大 MTU 为后续实测优化。

LIST_PAGE 的 kind=0 健康、1 隔离。首请求 offset=0/generation=0；之后回传首包的完整 8 字节 token。目录或隔离状态变化返回 CONFLICT，客户端最多从头重取三次；token 是运行期不透明版本，不当作固件或持久序号。总数最多 16，严格检查游标、条目数、app ID 顺序及重复；不可用 JavaScript Number 存储 u64。

STORAGE 成功负载（不含 status，所有整数小端）：

| offset | 类型/字段 |
|---|---|
| 0 / 2 / 4 | u16 schema=1 / u16 flags / u64 generation |
| 12 / 16 / 20 / 24 | u32 包分区总量 / 数据容量 / 包原始字节数 / 4 KiB 对齐占用 |
| 28 / 32 / 36 | u32 空闲 / 最大连续空闲 / 单包上限 |
| 40 / 42 / 44 / 46 | u16 条目上限 / 已装数量（含隔离）/ 隔离数量 / 保留0 |
| 48 | u32 应用 NVS 总容量；不表示可用 KV 文件空间 |
| 52 / 56 / 60 | u32 内部 RAM 总量 / 空闲 / 最大块 |
| 64 / 68 / 72 | u32 外部 RAM 总量 / 空闲 / 最大块 |
| 76 / 80 / 84 | u32 TinyRT allocator 限额 / 当前使用 / 本次 system init 后高水位 |
| 88 | u32 公共素材分区总容量 |

flags bit0 表示六项 RAM 指标有效；无效填0，客户端显示未知。runtime 三项独立有效，未覆盖 manager、线程、LVGL、BLE 等整机开销。RAM 数据为逐项采样、非同时冻结的精确快照。安装事务期间 STORAGE/APP_INFO 返回 BUSY，避免误报暂存空间。包更新需要额外新包大小的连续空闲区，当前没有自动碎片整理。

APP_INFO 前8字节为schema:u16、format:u16、execution:u8、fallback:u8、section_bits:u16；随后info72和title64。title为严格UTF-8、NUL+零填充；七个u32从offset144起依次为key_id、abi、permissions、memory_pages、instruction_budget、wasm_size、assets_size；offset172为aot_size，176..247为AOT配置。section_bits bit0=wasm、bit1=aot、bit2=assets、bit3=固定133232字节cover。仅返回验签/Wasm 验证后健康元数据；隔离包返回 VERIFY_FAILED。客户端用 `(app_id, version, whole_sha256, key_id)` 匹配官网/第三方目录，不能将自报标题或 ID 前缀认作官方认证。SDK CLI `storage` / `info --app-id flappy` 提供参考。

### 应用大厅接收窗口

应用服务初始化只加载目录。在“应用大厅”点击 `+` 后开启应用包接收窗口（target 2）。“固件升级”页开启固件接收窗口（target 0），“图片传输”页开启素材接收窗口（target 1）。每个页面只注册自己接收的 target。已绑定用户进入应用大厅时可开启只读管理广播。PREPARE和UNINSTALL在只读管理模式需要设备确认；远程安装许可不能扩展成其他应用操作。LAUNCH/STOP仅在用户手动开启的应用接收窗口接受。OTA模式拒绝应用安装/删除。HELLO/LIST/QUERY仍遵守连接认证门禁。

取消、超时或成功确认后关闭应用蓝牙会话。UI 保留独立的安装结果快照，FINISH 后正常断连不会抹掉成功。新简化入口为 `tools/internal/apps_push.py package.trpkg`，底层仍委托上述 SDK 协议；详见 [应用测试与存储边界](../../tools/docs/APPS_TESTING.md)。

### 封面与手机确认扩展

APP_COVER请求count限制1..206。回复头offset0为schema:u16=1、2为codec:u16=1、4为total:u32=133232、8为offset:u32、12为count:u16、14为reserved:u16=0、16为完整封面段SHA256[32]、48起数据。每段请求均匹配完整identity，客户端顺序组装后验证SHA与TRCOV001尺寸头。传输活跃时拒绝封面读取，避免争用带宽。

待确认凭据8字节：schema:u16=1、kind:u8（1删除、2安装）、reserved:u8=0、token:u32非零。MOBILE_STATUS回复12字节：schema:u16=1、kind:u8、state:u8、token:u32、result:u16、reserved:u16=0。state1等待、2执行、3完成、4取消、5超时；等待/取消/超时result=BUSY(6)，完成result为真实操作结果。断连后原token查询NOT_FOUND；禁止复用旧token。

请求15秒内必须由吧唧实际触摸或按键取消/确认；手机不能提交确认。确认安装绑定info72全部字段，15秒内开始START，超时撤回；断连撤回。远程接收窗口后续操作仍不能绕过物理确认。本地用户主动点击加号保留原接收流程。安装前客户端读取STORAGE，按完整新包向上对齐4096字节检查free与largest（更新也需要整个新包空间）；设备begin仍作最终判定。

SDK字段级接口和示例见 `esp32/tinyrt/specs/mobile-management.md`。


0x20 PREPARE_PERMISSIONS 用于安装前显示权限。`GET_DEVICE_INFO` 的可选字段 `"perm":1` 宣告该能力，USB 使用 EEOT INFO 获取同一 JSON。请求前 72 字节与 PREPARE 一致，末尾 4 字节为包头偏移 40 的小端 permissions。回复与 PREPARE 相同。设备把声明绑定到确认令牌、连接和精确包身份，传入包头不匹配时中止安装。0x13 仍接受原有 72 字节请求。旧工具远程确认时显示发送端未提供权限，传输期间从实际包头读取权限。最终提交仍执行完整包校验。

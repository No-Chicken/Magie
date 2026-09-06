# BLE OTA 协议规范

本文档描述 EEBadge ESP32 固件与手机 APP 之间的蓝牙 OTA 通信协议。

## 概述

**传输通道**：一条 BLE GATT service，支持**双 sink 分流**：
- `target = 0` (TARGET_APP)：固件升级，写入 `ota_N` 分区
- `target = 1` (TARGET_ASSET)：素材传输，写入 `storage` 分区

手机 APP 通过 START 命令里的 `target` 字段选择接收方，协议层（`ble_ota.c`）根据 target 将字节路由到对应的 sink 回调。

**设计原则**：
- 无配对、无链路加密：固件靠签名校验（RSA-3072）把关，素材不校验（理由见本文档末尾）
- 块级 CRC 校验 + 自动重传：每 32 KB 块对账一次，失败时原样重传该块（最多 5 次）
- 流控：write command 连续灌入，块结束时 VERIFY 对账，块与块之间无等待
- 原子性：START 到 FINISH 之间断连会让设备自动 abort，已提交的素材不受影响

---

## GATT Service 定义

**Service UUID**: `5377e411-0c9d-42a7-194b-5e8c71d23a6f`

| Characteristic UUID | 属性 | 用途 |
|---|---|---|
| `5377e412-...` (CTRL) | Write, Notify | 命令通道：START/FINISH/ABORT/VERIFY/ERASE；ACK 从这里 notify 回来 |
| `5377e413-...` (DATA) | Write, Write no response | 数据通道：纯字节流，客户端使用 write command 连续灌入；两种属性均由 ble_ota.c 注册 |

### MTU 协商

连接后协商 MTU（默认 517 字节）。分片大小 = `min(协商后的 MTU - 3, 480)`。ATT 的 opcode + handle 占 3 字节。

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
  - **固件** `0x4303` (ESP_ERR_IMAGE_INVALID)：签名不对，或非 app 镜像
  - **素材** `0x0103` (ESP_ERR_INVALID_STATE)：信封没收满就 FINISH，或状态不对

**超时**：FINISH 的 ACK 最长等 30 秒（固件签名校验 RSA-3072 在 240 MHz 上需要几百毫秒，加上镜像摘要时间）。

---

### 5. ABORT (0x03)

主动放弃本次传输。

**格式**：
```
[opcode: u8]
```

- `opcode = 0x03`

**行为**：
- 设备丢弃已收到但未 FINISH 的字节
- **固件**：调 `esp_ota_abort()`，OTA 槽恢复干净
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

**使用场景**：手机 APP 在上传新素材集之前先 ERASE，然后在**同一次连接里**传完所有新素材，避免中途断连留下「既没有旧素材也没有新素材」的半吊子状态。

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

**推荐编码工具**：`tools/bank_from_file.py`（需要 PIL）。

---

## 传输速率与块大小

**实测数据**（ESP32-S3 240 MHz，手机侧 Windows 11 + bleak）：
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

**边界**：设备侧的 `esp_ota_end()` 调用 `esp_secure_boot_verify_signature()`（CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT 开启）。

**结果**：
- 签名不对 → FINISH 返回 `ESP_ERR_IMAGE_INVALID`，OTA 槽恢复干净
- 签名正确 → 切换启动分区，下次重启进新固件
- 新固件启动失败 → IDF 的回滚机制自动退回旧固件（最多 1 次）

**未配对通道的含义**：任何人都能连上并**尝试**刷固件，但只有持有 `secure_boot_signing_key.pem` 签名的镜像才能通过校验。

---

### 素材传输

**无签名校验**：素材是数据不是代码，校验签名没有意义（设备不解码 bank，无法验证内容合法性）。

**风险边界**：
- 任何人都能替换壁纸 / 动画
- 恶意 bank 的爆炸半径：`gif_bank_open()` 读到非法数据时画占位图，**不是砖**
- 目录表有 16 个 slot 上限，写满后拒绝新传输（`ESP_ERR_NOT_FINISHED`）

**产品决定**：未配对通道是接受的后果，不是疏忽 —— 给素材签名的代价（编码挪到设备、PSRAM 占用、解码耗时）远大于「陌生人换壁纸」的风险。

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
| `0x4303` | ESP_ERR_IMAGE_INVALID | 固件 FINISH 时签名校验失败 |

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
- **固件 sink**：`components/svc/svc_ota.c`（调 `esp_ota_*` API）
- **素材 sink**：`components/svc/svc_assets.c`（写 `storage` 分区 + 维护 EEAS 目录）

### 手机侧（Python 参考）

- **协议层**：`tools/ble_ota_proto.py`（`bleak` 库）
- **固件推送**：`tools/ota_push.py`
- **素材推送**：`tools/assets_push.py`（支持 ERASE + 多文件原子上传）
- **素材编码**：`tools/bank_from_file.py`（PNG/GIF → EEGF bank）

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

**A**: 给 FINISH 留的余量。FINISH 那条 ACK 要等 `esp_ota_end()` 跑完签名校验（RSA-3072 在 240 MHz 上几百毫秒）+ 镜像摘要，所以所有命令用同一个超时上限。实际上 VERIFY 的 ACK 通常几毫秒就回来。

---

### Q: 重传 5 次还失败怎么办？

**A**: 脚本退出并提示用户「降低分片大小（`--chunk 244`）或靠近设备」。连续 5 次都对不上通常不是偶发丢包（那个重传 1-2 次就能过），而是 MTU 报得比实际能发的大、或环境干扰太强。

---

## 修改本协议时的注意事项

1. **`ble_ota.h` 里的常量必须与 `ble_ota_proto.py` 逐字节一致**，否则 START 就会失败
2. **信封格式（EENV）必须与 `svc_assets.c` 和 `assets_push.py` 对齐**
3. **新增命令时，`OP_NAMES` 字典（`ble_ota_proto.py`）要同步更新**，方便调试日志可读
4. **错误码用 IDF 标准的 `esp_err_t`**（`esp_err.h`），不要自造，PC 侧用 `0x01xx` 形式打印
5. **目录表格式（EEAS）改动时，同步更新 `tools/flash_assets.py` 和本文档**

---

**文档维护**：协议变更时同步更新本文档的「协议演进记录」和相关章节。

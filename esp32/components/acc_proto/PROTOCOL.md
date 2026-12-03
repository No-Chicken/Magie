# 吧唧外设协议 acc_proto v1

吧唧背面的 4 针 pogo 接口（5V / RX / TX / GND）通过 UART 连接手柄、桌面座等外设。支持本协议的手机或电脑客户端也可以通过 BLE，或用 Type-C 数据线经 EEOT 传输，为前台轻应用输入手柄状态和文本，例如 Wi-Fi 名称和密码。有线外设的电气和定界要求见第 2、3 节，各通道共用的文本报文见第 4 节，客户端连接步骤见第 5 节。

参考实现都在本目录，纯 C、只依赖标准头，可以整个目录拷进外设工程：

| 文件 | 用途 |
|---|---|
| `acc_frame.h/.c` | CRC16、COBS、内帧编解码、UART 逐字节接收 |
| `acc_msg.h/.c` | 类型号、按键位、各报文的打包与长度校验，包括文本分片与字段提示 |
| `acc_device_session.h/.c` | **外设侧**状态机（吧唧固件不编译它，只有主机测试覆盖） |
| `acc_host_session.h/.c` | 吧唧侧状态机，pogo 与 BLE 共用 |
| `acc_wipe.h` | 清零收帧缓冲，避免文本（可能是密码）残留在内存里 |

有线联调可用 USB-UART 转接板模拟手柄。BLE 联调可用电脑发送文本，手机端也可参考同一客户端实现。[手柄模拟器](../../tools/dev/acc_emulator.py) · [BLE 输入客户端](../../tools/dev/ble_input.py) · [配图生成脚本](img/gen_figs.py)

## 1. 原则

- **外设只能输入和输出**：外设通道碰不到管理、OTA、设置或传输模块，前台子应用可以接收外设输入。
- **输入只给子应用**：吧唧系统界面不响应外设按键，只有外设的 HOME 键由吧唧保留，用于从子应用返回大厅。
- 手柄周期上报完整状态。文本以字段为单位确认和重发，见第 4 节。
- **分层**：两条通道共用内帧、握手和文本报文。UART 用 COBS 定界，以引脚电平和心跳判断在位；BLE 用 GATT 传送整帧，以认证和断连事件管理连接。

![协议分层](img/fig1-layers.png)

## 2. 电气

![pogo 电气连接](img/fig7-hardware.png)

吧唧侧（S31 V2）：UART1，TX=GPIO46、RX=GPIO47，各串 499Ω；RX 使用固件内部下拉，同时承担在位检测。5V 经串联肖特基进入吧唧的 VBUS，用于充电。

外设必须满足：

- 3.3V LVTTL 电平。5V 逻辑的 MCU 必须加电平转换。
- TX 推挽输出，**上电后空闲为高电平**，串联 499Ω～1k。在外设把 TX 拉高之前，吧唧认为"没有外设"。
- RX 需要上拉（MCU 内部上拉即可），串联 499Ω～1k。
- 5V 不是必需的：在位检测和协议只依赖 TX。给吧唧供电时建议按 5V / 1A 设计；带电池的外设可以自行决定是否给吧唧充电。
- pogo 触点外露，RX、TX、5V 建议都加 ESD 器件；GND 针做长，最先接通、最后断开。

UART 参数：**115200 波特，8N1，无流控**，不协商波特率。

## 3. L1 链路层与 UART 定界

![帧格式](img/fig2-frame.png)

内帧，所有多字节整数一律小端：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | ver | u8 | 固定 `0x01`，其他值整帧丢弃 |
| 1 | type | u8 | 报文类型，见第 4 节 |
| 2 | seq | u8 | 发送方逐帧加 1，自然回绕；接收方只用来统计丢帧 |
| 3 | len | u8 | payload 长度，0..58 |
| 4 | payload | len 字节 | |
| 4+len | crc16 | u16 | CRC-16/CCITT-FALSE（poly 0x1021，init 0xFFFF，不反射，xorout 0），覆盖 ver..payload |

整帧 6..64 字节。UART 上发送 `COBS(内帧) + 0x00`，线上一帧最长 66 字节。接收方逐字节累积，遇到 `0x00` 解码一次；缓冲超过 66 字节还没见到 `0x00`，就丢弃到下一个 `0x00`。解码后依次检查长度 ≥ 6、`4 + len + 2 == 解码长度`、CRC、ver，任何一项不过就丢弃并计数，不回应。连续的 `0x00` 产生的空帧合法，发送方可以先发一个 `0x00` 冲掉对端残留的半帧。

### 测试向量（所有实现必须一致）

| 用例 | 字节（十六进制） |
|---|---|
| CRC 校验值 | `crc16("123456789") = 0x29B1` |
| INPUT_GAMEPAD 内帧（seq=5，A+RIGHT，LX=127） | `01 10 05 0A 01 80 00 00 7F 00 00 00 00 00 4B 98` |
| 同上，UART 线上 | `07 01 10 05 0A 01 80 01 02 7F 01 01 01 01 03 4B 98 00` |
| HELLO 内帧（caps=1，pid=1，fw=0x0100，buttons_present=0xF30F，name="DIY Pad"） | `01 01 00 16 00 01 00 00 01 00 00 01 0F F3 00 00 00 00 07 44 49 59 20 50 61 64 9E 95` |
| 同上，UART 线上 | `03 01 01 02 16 02 01 01 02 01 01 04 01 0F F3 01 01 01 0B 07 44 49 59 20 50 61 64 9E 95 00` |
| WELCOME 内帧（status=0，minor=0，session=1） | `01 02 00 04 00 00 01 00 39 AC` |
| 同上，UART 线上 | `03 01 02 02 04 01 02 01 03 39 AC 00` |
| INPUT_TEXT 内帧（seq=0，txn=7，field=1，测试文本为 8 个 ASCII 数字） | `01 11 00 0C 07 01 08 00 31 32 33 34 35 36 37 38 F3 26` |
| TEXT_PROMPT 载荷（field=1，SECRET，max=64，label="Key"） | `01 01 40 03 4B 65 79` |

`tests/host/acc_proto/test_acc_proto.c` 与 `tools/tests/test_acc_proto.py` 校验同一组字节。

## 4. L3 报文

| type | 名称 | 方向 | 说明 |
|---|---|---|---|
| 0x00 | NOP | 外设 → 吧唧 | 纯文本 UART 外设的空闲心跳 |
| 0x01 | HELLO | 外设 → 吧唧 | 握手 |
| 0x02 | WELCOME | 吧唧 → 外设 | 握手回复 |
| 0x03 | BYE | 双向 | 断开 / 请求重新握手 |
| 0x10 | INPUT_GAMEPAD | 外设 → 吧唧 | 手柄完整状态 |
| 0x11 | INPUT_TEXT | 外设 → 吧唧 | 文本字段的一个分片 |
| 0x12 | TEXT_EDIT | 外设 → 吧唧 | 焦点文本的完整新值（分片） |
| 0x20 | HOST_STATE | 吧唧 → 外设 | 输出状态；v1 全 0，只当心跳 |
| 0x21 | TEXT_ACK | 吧唧 → 外设 | 一个字段的处理结果 |
| 0x22 | TEXT_PROMPT | 吧唧 → 外设 | 发布或撤销输入字段 |
| 0x23 | TEXT_FOCUS | 吧唧 → 外设 | 焦点切换或退出 |
| 0x24 | TEXT_SET | 吧唧 → 外设 | 焦点的当前值（分片） |
| 0x25 | EDIT_ACK | 吧唧 → 外设 | 一次 TEXT_EDIT 的处理结果 |
| 0x70–0x7F | VENDOR | 双向 | pogo UART 上的 DIY 应用载荷，需已握手 |

type 按高 4 位分组：0x0X 会话控制（握手、断开、心跳），0x1X 外设 → 吧唧的输入（手柄、文本），0x2X 吧唧 → 外设的输出与回执（状态、确认、提示、焦点），0x70–0x7F 留给 DIY。所以同一功能的“请求”和“确认”分在两组，例如 INPUT_TEXT 0x11 与 TEXT_ACK 0x21、TEXT_EDIT 0x12 与 EDIT_ACK 0x25。新增报文按方向放进对应分组的空号，不改动已有编号。

DIY 外设在 ACTIVE 会话中用 `acc_device_send_vendor` 发送，注册 `on_vendor` 接收。双方仅开放 0x70–0x7F，载荷 0..58 字节。每个方向发送和接收的最小间隔均为 20 ms。手柄、握手、心跳和系统消息独立处理。发送成功返回 0，限频返回 1，未连接返回 -2，参数或传输错误返回 -1。

TinyRT 应用需要 ACCESSORY 权限（512），用 `acc_send(type, buf, len)` 发送。收到 DIY 帧时派发 kind 13，x 是类型，y 是载荷长度，arg 为 0。仅本次事件回调可以用 `acc_read(dst, capacity)` 读取一次，成功返回字节数。容量不足返回 -1，可在同一回调扩大缓冲重试。没有待取数据返回 -2。接收队列可保存八个帧，满时丢弃新帧。应用停止或外设重新握手后丢弃排队帧。

其他类型号保留：吧唧忽略并计入 unknown_type。payload 长度和类型定义不符时整帧丢弃。

![会话报文](img/fig4-session-messages.png)

**HELLO（0x01）**，15 + name_len 字节：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | proto_minor | u8 | 外设实现的次版本号，v1.0 填 0 |
| 1 | caps | u8 | bit0 GAMEPAD，bit1 TEXT，bit2 FOCUS（焦点式文本），可同时设置。三位均为 0 时回 status=2，忽略其他位 |
| 2 | vendor_id | u16 | 0x0000 = DIY / 未登记 |
| 4 | product_id | u16 | |
| 6 | fw_version | u16 | |
| 8 | buttons_present | u32 | 外设实际有哪些键，位定义同 INPUT_GAMEPAD |
| 12 | axes_present | u8 | bit0 LX，1 LY，2 RX，3 RY，4 LT，5 RT |
| 13 | outputs | u8 | bit0 震动，bit1 玩家灯（v1 只记录） |
| 14 | name_len | u8 | 0..32 |
| 15 | name | 字节 | 只用于日志；吧唧只保留可打印 ASCII，其余替换为 `?` |

**WELCOME（0x02）**，4 字节：`status u8`、`proto_minor u8`（吧唧支持的次版本）、`session u8`（1..255，每次建立连接递增，跳过 0）、`flags u8 = 0`。status：0 OK、1 版本不支持、2 没有支持的能力、3 忙。外设收到非 0 的 status 后改为每 1 s 重发一次 HELLO。

**BYE（0x03）**，1 字节 `reason`：0 正常关机、1 错误、2 REHELLO（吧唧没有和你建立会话，请重新握手）。外设收到任何 BYE 后立刻回到 IDLE 并**马上**发一次 HELLO。

**HOST_STATE（0x20）**，4 字节：`rumble u8`（0..100）、`led u8`（bit0..3）、`reserved u16 = 0`。v1 固定全 0。

### 文本输入

所有整数字段都是 u8，长度与偏移以 UTF-8 **字节**计。只在协商了 TEXT 的 ACTIVE 会话中交换以下三种报文。

![表单式文本报文](img/fig12-text-form-messages.png)

| 报文 | payload（依次排列） |
|---|---|
| INPUT_TEXT | `txn, field, total, offset, data[0..54]` |
| TEXT_ACK | `txn, field, status` |
| TEXT_PROMPT | `field, flags, max, label_len, label[0..32]` |

- 外设为每次新提交分配新的 txn，按 offset 升序发送各片。field 为 0..3，total 为 0..128。空文本发一片，total 和 offset 都为 0。越界的 field、total 和不完整的报头计入长度错误，整帧丢弃。
- 吧唧按字段重组。offset 必须等于已收字节数，片段的 txn、total 必须一致，且末尾不得超过 total。顺序错误时清除该字段未完成的内容，回 INVALID。UTF-8 只在字段完整后校验，允许字符跨片，拒绝非法编码、C0 和 DEL。
- 最后一片完成后回 TEXT_ACK。0 OK 表示完整字段已进入前台应用的输入队列，1 INVALID 表示文本、顺序或长度不合法，2 BUSY 表示没有接收者、字段已撤销或队列满。外设在 300 ms 内没有收到匹配的 ACK 时，用原 txn 从第一片重发，最多三次。每个字段记录最近完成事务的 txn 和 status，同一事务再次完成时只重发 ACK。重新握手和断开时清空重组与去重状态。
- TEXT_PROMPT 的 flags bit0 为 SECRET，其他位填 0。SECRET 字段在终端或表单中掩码输入，日志只记字段号和状态。max 为 1..128 时发布字段并限制 UTF-8 字节数，0 撤销。label 是最多 32 字节的 UTF-8 文本，控制字符校验与输入相同。吧唧在 WELCOME OK 后按字段号升序重放有效字段，会话中也可随时更新。

### 焦点式文本（FOCUS）

手机或电脑编辑端在 HELLO 中声明 caps bit2 FOCUS。吧唧上的前台应用（TinyRT Level 9 `text_focus`）一次只有一个输入焦点，编辑端只显示一个输入框并随焦点切换。双方都传完整值，不传差量，规则为最后写入者胜。只声明 TEXT 的旧外设继续使用上面的表单报文。

整数一律小端，长度与偏移按 UTF-8 **字节**计，单个值不超过 256 字节。

![焦点式文本报文](img/fig10-focus-messages.png)

| 报文 | payload（依次排列） |
|---|---|
| TEXT_FOCUS（0x23） | `rev u16, state u8, flags u8, max u16, hint_len u8, hint[0..32]` |
| TEXT_SET（0x24） | `rev u16, flags u8, caret i16, total u16, offset u16, data[0..49]` |
| TEXT_EDIT（0x12） | `focus_id u16, id u16, flags u8, caret i16, total u16, offset u16, data[0..47]` |
| EDIT_ACK（0x25） | `id u16, rev u16, status u8` |

- **rev**：由吧唧维护的版本号。每次被接受的改动都会递增，包括编辑端改动、应用的 `text_set` 和焦点切换。
- **TEXT_FOCUS**：state 1 表示获得或切换焦点，0 表示退出（BLUR）。flags 与应用的 `text_focus` 相同：bit0 SECRET，bit1 MULTILINE（允许 LF），高 4 位为键盘类型（0x00 文本、0x10 数字、0x20 URL、0x30 ASCII，例如 Key 或密码，应关闭自动纠错和首字母大写）。max 为本框字节上限，hint 是输入框的标签或占位文字。state 1 的 rev 是该焦点的编号，同一焦点重连重放时沿用。随后发送的 TEXT_SET 携带当前值及其版本。
- **TEXT_SET**：按 offset 升序分片，total 为整值长度，收齐后整体替换编辑端的值。caret 为光标字节位置，−1 表示未知。flags bit0 MASKED 表示 SECRET 焦点：只发一片，total 为长度，不带内容，编辑端显示同样数量的圆点，从空白开始输入。
- **TEXT_EDIT**：编辑端每次改动（逐字键入、粘贴、删除、输入法上屏）都发送整值。每片的 focus_id 填建立本次焦点时 TEXT_FOCUS 的 rev，后续 SET 或 ACK 的 rev 不改变这个编号。id 由编辑端递增，同一次改动的各片使用同一 id。切换焦点后终止旧编辑及其重试。flags bit0 COMMIT 表示点了「完成」或单行回车，bit1 CANCEL 表示「取消」。输入法组字（未上屏）期间不要发送。
- **EDIT_ACK**：吧唧在最后一片完成后回复。status 0 OK（rev 为改动后的版本），1 INVALID（顺序、长度或 UTF-8 不合法；未声明 MULTILINE 时包含 LF 也算），2 BUSY（当前没有焦点，或 focus_id 已经过期）。编辑端 300 ms 内没收到匹配的 ACK 时，用同一 id 从第一片重发，最多三次；同一 id 重复完成时，吧唧只重发上次的结果。
- **防回滚**：编辑端有尚未确认的 EDIT 时，丢弃收到的 TEXT_SET。建立焦点后接收随附的首个 SET，即使版本与 FOCUS 相同。收到成功 ACK 后记下其中的值版本，后续按 16 位循环序号丢弃旧 SET。
- 握手：吧唧在 WELCOME OK 后，若应用有焦点，立即重放 FOCUS 与 SET。断开和重新握手时清除重组状态。
- 窗口：应用调用 `text_focus` 时，吧唧自动打开 BLE 输入窗口（需已绑定）。退出焦点约 1 s 后关闭（应用自己用 `link_open` 打开的窗口除外）。pogo 文本外设同样可以声明 FOCUS，走同一流程。
- 多条链路可同时连接：焦点同时镜像到 pogo、USB 和 BLE 各端，任一端的编辑都会生效（事件来源分别为 0、2 和 1）。一端的编辑不会自动转发给其他端；应用调用 `text_set` 时各端都会收到。USB 编辑端已握手并声明 FOCUS 时，`text_focus` 不再自动打开 BLE 窗口。

![焦点式文本时序](img/fig11-focus-sequence.png)

电脑联调：`python tools/dev/ble_input.py --focus`。终端显示吧唧当前的焦点和值。输入一行并回车即替换整值并 COMMIT；`/live 文本` 逐字发送，用于测试实时同步；`/cancel` 发送 CANCEL；空行退出。

### INPUT_GAMEPAD（0x10）

子应用接收一个手柄的完整状态。手柄可以走 pogo 或 BLE，两路同时连接时应只让其中一路发送手柄输入。另一条链路仍可作为纯文本输入端。例如 pogo 手柄保持连接时，已绑定电脑可通过 BLE 提交文本。

![手柄报告](img/fig3-gamepad-report.png)

payload 固定 10 字节：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | buttons | u32 | 位定义见下 |
| 4 | lx, ly, rx, ry | i8 × 4 | −127..127（−128 按 −127 处理）；+X 右、+Y 下；没有的轴填 0 |
| 8 | lt, rt | u8 × 2 | 0..255；没有就填 0 |

按键沿用 W3C Standard Gamepad 的顺序，**按位置定义**：A 下、B 右、X 左、Y 上。

| bit | 键 | bit | 键 |
|---|---|---|---|
| 0 | A（下） | 8 | SELECT |
| 1 | B（右） | 9 | START |
| 2 | X（左） | 10 | L3 |
| 3 | Y（上） | 11 | R3 |
| 4 | LB | 12 | UP |
| 5 | RB | 13 | DOWN |
| 6 | LT（数字） | 14 | LEFT |
| 7 | RT（数字） | 15 | RIGHT |
| 16 | **HOME（宿主保留）** | 17–23 | 保留，必须为 0 |
| 24–31 | FN1–FN8（自定义功能键） | | |

外设规则：

1. 消抖由外设负责，推荐**首沿即报**：检测到第一个边沿就上报，然后锁定 5 ms 忽略抖动；扫描不低于 1 kHz。有模拟扳机时，LT/RT ≥ 128 同时置位 bit6/bit7。
2. 状态变化立即发送，两帧间隔不小于 4 ms。
3. 没有变化时每 100 ms 发一次当前状态，这同时就是心跳。
4. 吧唧不做 SOCD 处理（同时按住相反方向原样转交）。

## 5. L2 会话

### BLE GATT 传输

前台子应用打开输入窗口后，客户端按既有广播 UUID `5377e411-0c9d-42a7-194b-5e8c71d23a6f` 发现吧唧，通过已绑定并认证的 LESC 连接查找输入服务 `5377e415-0c9d-42a7-194b-5e8c71d23a6f`。RX 使用 `5377e416-0c9d-42a7-194b-5e8c71d23a6f`，支持加密认证后的 Write 和 Write Without Response。TX 使用 `5377e417-0c9d-42a7-194b-5e8c71d23a6f`，客户端先订阅 Notify，再发送 HELLO。

ATT MTU 至少为 67。一次写入或通知直接承载一帧 6..64 字节的内帧，省略 UART 的 COBS 编码与 0x00 分隔符。长度越界的写入返回 `BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN`。认证连接建立时进入 WAIT_HELLO，断开时回到 ABSENT。BLE 会话由连接管理，ACTIVE 不发送 HOST_STATE 心跳，也不根据 350 ms 空闲超时。BLE 上的 VENDOR 帧丢弃并计数。

电脑测试时在吧唧上打开接收文本的子应用，然后在仓库的 `esp32/` 目录运行 `python tools/dev/ble_input.py`，按字段提示输入。已知地址可以传 `--address`。公开字段可以预填，例如 `--field 0=Lab`。SECRET 字段使用终端隐藏输入，自动化工具可通过私有 stdin 管道向 `--stdin-field N` 提供一行 UTF-8 值。

**输入窗口与蓝牙占用。** 吧唧不会在后台为轻应用扫描设备。持有 `REMOTE_INPUT` 的前台子应用调用 `link_open(TINYRT_LINK_BLE)`，取得窗口后由吧唧广播，手机或电脑扫描并连接。如果尚未绑定设备，或配对、OTA、图传、应用安装等流程正在占用窗口，调用返回 `-2`。同一时刻只有一个流程能占用窗口。输入期间固件不接收固件包、素材或应用包，管理请求返回忙。

调用 `link_close()`、退出或切换子应用都会关闭输入窗口。广播后 120 秒内未建立认证连接，窗口会自动关闭。已认证连接不受此计时限制；对端断开后，吧唧恢复广播并重新计时。

子应用通过 `link_status()` 查询窗口状态，或从 LINK 事件的 `x` 取得最新状态。返回值为 0（关闭）、1（广播）、2（已认证）或 3（已完成 HELLO 握手，协议会话 ACTIVE）。

**手机客户端接入**。两种输入方式共用下列发现与订阅步骤。第 3 至 6 步描述 Level 8 表单。支持 Level 9 焦点输入的客户端还应在 HELLO 中设置 bit2 FOCUS，按第 4 节「焦点式文本」处理焦点编号、分片和应答。

1. 首次使用时，在吧唧的「设置 → 配对」点「开始配对」，用手机连接并在手机上输入吧唧显示的六位码。吧唧只保存一个绑定设备。换手机时需先在同一页选择并确认「解除配对」。后续输入直接复用绑定。
2. 子应用打开输入窗口后，扫描广播 UUID `…e411` 并连接，确认链路已加密认证，协商 MTU ≥ 67。
3. 订阅 TX（`…e417`）Notify，然后向 RX（`…e416`）写 HELLO，`caps` 置 bit1 TEXT（纯文本客户端 `caps = 0x02`）。
4. 收到 WELCOME OK 后，吧唧按字段号升序重放已发布的 TEXT_PROMPT。客户端按字段号创建或更新输入框，用密码框显示 SECRET 字段，收到 `max=0` 时撤下对应输入框。
5. 用户提交后按第 4 节分片发送 INPUT_TEXT，等待 `txn` 和 `field` 都匹配的 TEXT_ACK。300 ms 未收到匹配的 ACK 时，用原 `txn` 从首片重发，最多重发三次。收到 BUSY 或 INVALID 时先处理原因，再用新 `txn` 提交。
6. TEXT_ACK 的 OK 表示完整字段已进入前台子应用的输入队列。Wi-Fi 模板收到两个字段后会关闭 BLE 输入窗口，再启动 Wi-Fi 并请求 HTTPS。联网结果显示在吧唧屏幕上。

### USB 数据线（EEOT ACC）

吧唧的 Type-C 口是芯片自带的 USB Serial/JTAG，固件升级和应用安装在这条线上走 EEOT 帧（`"EEOT"`、ver=1、type、seq u32、len u32、payload、CRC32，见 `svc_ota_wire.h`）。EEOT 的 type 11 **ACC** 承载本协议的内帧，与 BLE 一样省略 COBS：

| 方向 | payload |
|---|---|
| 请求 | 空（只取吧唧待发的帧），或一帧 6..64 字节的内帧 |
| 应答（type `0x8B`，seq 原样带回） | `status u32`、`pending u8`、随后为若干完整内帧（每帧按 len 自定界） |

- status：0 成功；`0x103`（INVALID_STATE）表示没有前台应用；`0x104`（INVALID_SIZE）表示内帧长度越界。pending 是应答之后仍在排队的帧数，大于 0 时主机应立即再发一个空请求取走。
- EEOT 保持一问一答：吧唧不主动写 USB，WELCOME、TEXT_ACK、TEXT_PROMPT、TEXT_FOCUS、TEXT_SET、EDIT_ACK 和 HOST_STATE 都排进出站队列（1.5 KiB），**只由 ACC（type 11）的应答捎带**。QUERY、START、DATA、FINISH、CANCEL、STATUS、INFO、ERASE、MANAGEMENT、RESULT_ACK 的应答与没有输入会话时逐字节相同。新会话握手时丢弃旧会话没取走的帧，离开 ACTIVE 时清空队列。
- **何时应答**：前台应用运行，**并且**数据线连着电脑（收到 USB SOF）时。只插充电器或用电池时不进入输入模式。没有应用时 USB 不在读（发布版）或不应答 ACC（接收页打开时回 INVALID_STATE）。应用运行期间，ACC 以外的 EEOT 请求一律不应答，与接收页没打开时相同，网页和 APP 的升级判断不变。
- **按需占用内存**（发布版）：USB 驱动和接收任务只在需要时建立。应用运行中接上电脑，约 100 ms 内（应用每帧轮询，最慢一个应用节拍）装驱动并建 4 KiB 栈的接收任务，接收缓冲用 82 字节静态区；主机在这之前发的 HELLO 没有应答，重发即可。SOF 持续消失 1 s、应用退出时结束输入模式。输入模式和接收页都关闭后，接收任务自行退出并卸载驱动。接收页照旧用 12 KiB 栈和 32 KiB 缓冲，关闭后同样归还。卸载驱动不关 USB 时钟和 PHY，电脑上的串口不会消失或重新枚举，esptool 复位进下载模式由硬件完成，不受影响。
- **可信与窗口**：与 pogo 相同，数据线物理接入即可用，不要求 BLE 配对，也不需要 `link_open`。手柄需要应用订阅 `TINYRT_IN_GAMEPAD`，文本仍需 `REMOTE_INPUT` 权限的 `text_prompt` / `text_focus`。
- **会话与超时**：沿用 pogo 吧唧侧状态机。应用启动约 10 ms 后进入 WAIT_HELLO；握手前的输入回 BYE(REHELLO)。ACTIVE 中 350 ms 收不到合法帧就投递「全部松开 + CONNECTED=0」并回到 WAIT_HELLO。所以主机必须每 100 ms 至少发一帧：手柄发当前状态，纯文本端发 NOP。空请求不算心跳。吧唧每 200 ms 排一帧 HOST_STATE，主机 600 ms 收不到吧唧的帧就重新 HELLO。应用退出时会话立即结束，按键松开，字段与焦点清除。
- **与升级、安装互斥**：有线输入会话 ACTIVE 期间，USB 上的 START 回 `0x107`（ESP_ERR_TIMEOUT，网页和 APP 按「等徽章上的操作结束再重试」处理），不接收固件、素材或应用包。这段「输入期」从吧唧回 WELCOME OK 开始，到下列任一情况立即结束：
  - 主机 350 ms 没发合法的 ACC 内帧（网页切到别的页面、关掉页面、拔线都属于这种，空请求不算）；
  - 主机发 BYE；
  - 前台应用退出（进 OTA 或接收页前必然先退出应用）。

  所以网页从「遥控器」切到「系统升级」时，只要停发 ACC，最多 0.35 s 后 START 就会被受理；先发一个 BYE 则立即受理。
- **与 pogo、BLE 并存**：三条链路各有一个会话，同时在线时手柄状态后到先得，任一路断开都会投递一次「全部松开」，所以同一时刻应只让一路发手柄。文本事件的来源号为 2。USB 上不转发 VENDOR 帧。
- **S31 回复晚一拍**：USB Serial/JTAG 有时把最后一条回复留在设备端，直到下一次写出才发出。主机发完请求后若 50 ms 内没收到应答，就补发一个空 ACC 请求把它推出来；多出的应答照常处理其中的帧。
- 开发固件里同一个口还有 EEDB 调试桥和日志，EEDB 按帧头把 EEOT 帧交给同一个接收器，ACC 在开发版和发布版行为相同。
- 电脑联调：在吧唧上打开应用，运行 `python tools/dev/usb_input.py --port COM9`（`--demo` 只握手、点 A 并扫一遍左摇杆）。同一个串口同时只能由一个程序打开。

### 吧唧侧（pogo UART）

![pogo 手柄连接、握手和拔出时序](img/fig5-sequence.png)

![吧唧侧 pogo UART 会话状态机](img/fig8-fsm.png)

| 状态 | 行为 | 离开条件 |
|---|---|---|
| ABSENT | 忽略串口数据，等 RX 上升沿中断；开机时先读一次电平 | RX 连续 10 ms 为高 → WAIT_HELLO |
| WAIT_HELLO | 收帧 | 握手前收到 INPUT_GAMEPAD 或 INPUT_TEXT，回 BYE(REHELLO)，每 100 ms 最多一次。接受 HELLO 后回 WELCOME OK 并进入 ACTIVE。RX 连续 50 ms 为低时回到 ABSENT。 |
| ACTIVE | 投递输入；每 200 ms 发一次 HOST_STATE | 见下 |

ACTIVE 中：

- INPUT_GAMEPAD：剥离 HOME 与保留位后，状态变化才投递给子应用；HOME 从 0 变 1 时返回大厅。
- 再次接受 HELLO（如外设重启）时开启新会话，session 加 1 并回 WELCOME。旧会话支持 GAMEPAD 时先投递一次「全部松开」。
- 收到 BYE → WAIT_HELLO。
- 350 ms 没收到合法帧：RX 为低 → ABSENT（拔出）；RX 为高 → WAIT_HELLO。
- 1 s 内 CRC 错误超过 20 次 → WAIT_HELLO。
- 每 100 ms 处理超过 50 帧时，多出的直接丢弃。

协商了 GAMEPAD 的会话离开 ACTIVE 时，吧唧先向子应用投递一次「全部松开 + CONNECTED=0」。纯文本会话结束时会清除文本重组和去重状态。

### 外设侧（pogo UART，acc_device_session）

- **IDLE**：TX 拉高后每 100 ms 发一次 HELLO。收到 WELCOME OK → ACTIVE；收到非 0 status → 改为每 1 s 一次。
- **ACTIVE**：手柄按 INPUT_GAMEPAD 的规则发送，纯文本外设空闲时每 100 ms 发 NOP。收到任何 BYE → IDLE 并立即发 HELLO。600 ms 没收到吧唧的帧（HOST_STATE、WELCOME、TEXT_ACK、TEXT_PROMPT 或 VENDOR）→ 停止输出，回到 IDLE。

最简外设：HELLO 内容固定，可以把编码好的线上字节直接写成常量数组；只需要识别 WELCOME（type 0x02、status 0）和 BYE（type 0x03）。

### 时间常数

| 常数 | 值 |
|---|---|
| RX 高电平判定在位（pogo） | 10 ms |
| RX 低电平判定离开（pogo，WAIT_HELLO） | 50 ms |
| HELLO 重发间隔（pogo 外设） | 100 ms（被拒绝后 1 s） |
| INPUT_GAMEPAD 最小间隔 / 空闲心跳（pogo 手柄） | 4 ms / 100 ms |
| 吧唧判定 pogo 外设超时 | 350 ms |
| HOST_STATE 周期（pogo） | 200 ms |
| pogo 外设判定吧唧超时 | 600 ms |
| 纯文本外设空闲 NOP（pogo） | 100 ms |
| TEXT_ACK 等待 / 重发次数 | 300 ms / 最多 3 次 |
| BLE 输入窗口等待认证连接 | 120 s |

### pogo UART 断开与异常

| 场景 | 过程 | 按键状态 |
|---|---|---|
| 接触抖动 < 350 ms | 坏帧被 CRC 丢弃，双方都不超时；下一帧带完整状态 | 保持，不会因一次抖动松开 |
| 断开 350～600 ms 后恢复 | 吧唧先超时并松开，外设仍在发 INPUT；吧唧回 BYE(REHELLO)，外设立刻 HELLO 重新握手 | 断开期间松开，恢复后按真实状态投递 |
| 断开 > 600 ms | 双方超时，外设回到 IDLE 定时 HELLO | 同上 |
| 吧唧重启，外设一直有电 | 吧唧开机读到 RX 为高 → WAIT_HELLO；收到 INPUT → BYE(REHELLO) → 重新握手 | 新会话从头开始 |
| 外设重启 | 外设发 HELLO，吧唧先松开再开新 session | 先松开 |
| 外设不握手直接发 INPUT | 吧唧一直回 BYE(REHELLO)，不投递任何输入 | 不按协议的外设不会被当成手柄 |
| 插的是普通串口设备 | COBS 或 CRC 不通过，全部丢弃计数，不回复 | 无影响 |

## 6. 吧唧侧集成

![模块与依赖](img/fig9-modules.png)

| 层 | 位置 | 职责 |
|---|---|---|
| BSP | `components/bsp_magie/bsp_acc_port.c` | UART 收发、RX 内部下拉、在位上升沿中断；没有外设口的板返回 NOT_SUPPORTED |
| 服务 | `components/svc/system/svc_accessory.c` | 任务驱动 acc_host；手柄状态交给 `svc_apps_gamepad()`；HOME 在子应用运行时走与 KEY1 相同的返回路径 |
| 应用服务 | `components/svc/apps/svc_apps*.c` | 手柄事件队列：按键变化保序、摇杆合并；切换应用时屏蔽仍按住的键；订阅时补发当前状态 |
| BLE 传输 | `components/ble_ota/ble_acc.c` | 输入服务的 GATT 特征，与 OTA 服务登记在同一张 GATT 表；只在输入窗口打开且连接已认证时收帧 |
| BLE 会话 | `components/svc/system/svc_link.c` | 以「仅输入」方式占用传输窗口，驱动 BLE 侧 acc_host，120 s 无连接自动释放 |
| USB 会话 | `components/svc/system/svc_usb_input.c` | 由 USB 接收任务驱动的吧唧侧会话和出站队列；EEOT ACC 的分派在 `transfer/svc_ota_usb.c` |
| 文本队列 | `components/svc/apps/svc_apps_text.c` | pogo、USB 与 BLE 的文本汇入同一个 4 项队列，只投递给当前会话的子应用；切换应用时清空 |

`svc_accessory` 通过 BSP 和 acc_proto 驱动 UART 外设，并向应用服务投递输入。`svc_link` 通过 `svc_transfer_open_input()` 和 `svc_transfer_close_input()` 管理 BLE 输入窗口。两路文本在 `svc_apps_text` 汇入同一队列。

子应用侧：

- 手柄：订阅 `TINYRT_IN_GAMEPAD`（0x100），处理 `TINYRT_EV_GAMEPAD`（kind 8）。[SDK 手柄事件格式](https://github.com/No-Chicken/tinyrt-sdk/blob/main/specs/gamepad.md)
- 文本（API Level 8）：清单声明 `REMOTE_INPUT`（4096）权限，用 `text_prompt` 在两条通道上发布或撤销字段。接收 pogo 文本无需打开 BLE 窗口。
- 收到 `TINYRT_EV_TEXT`（kind 14）后，在本次回调内调用 `text_read` 读取一次。`x` 是字段号，`y` 是字节数，`arg` 是来源（0 为 pogo，1 为 BLE，2 为 USB 数据线）。`TINYRT_EV_LINK`（kind 15）的 `x` 报告 BLE 窗口状态。Wi-Fi 配网模板还使用 `WIFI_CONFIG` 和 `NETWORK` 完成联网。[SDK 接口](https://github.com/No-Chicken/tinyrt-sdk/blob/main/docs/api.md) · [Wi-Fi 输入模板](https://github.com/No-Chicken/tinyrt-sdk/tree/main/templates/wifi_input)

![手柄 INPUT_GAMEPAD 报文与轻应用事件的映射](img/fig6-guest-event.png)

开发固件可用 EEDB 的 `pad` / `keypad` 注入手柄状态，走与 pogo 手柄相同的 `svc_apps_gamepad()`；链路计数在 EEDB `status` 的 `accessory` 字段里，见 [tools/docs/EEDB.md](../../tools/docs/EEDB.md)。

## 7. v1 不做的事

系统界面的十字键导航；内置手柄反馈（HOST_STATE 只当心跳）；旋钮、传感器等通用输入报文；HID 透传；SPI / I2C 传输；pogo 链路层认证加密；多手柄状态合并。按外设类别自动启动对应应用也不在 v1。

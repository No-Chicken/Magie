# 吧唧外设协议 acc_proto v1

吧唧背面有 4pin pogo（5V / RX / TX / GND），可以吸附到手柄、桌面座等外设上。本文写给外设的硬件和固件开发者，以及维护吧唧侧实现的人：电气要求、线上格式、握手与断开规则、吧唧会怎么把输入交给子应用。

参考实现都在本目录，纯 C、只依赖标准头，可以整个目录拷进外设工程：

| 文件 | 用途 |
|---|---|
| `acc_frame.h/.c` | CRC16、COBS、内帧编解码、UART 逐字节接收 |
| `acc_msg.h/.c` | 类型号、按键位、各报文的打包与解包（定长、校验 len） |
| `acc_device_session.h/.c` | **外设侧**状态机（吧唧固件不编译它，只有主机测试覆盖） |
| `acc_host_session.h/.c` | 吧唧侧状态机 |

没有外设硬件时，可以用 USB-UART 转接板和 [tools/dev/acc_emulator.py](../../tools/dev/acc_emulator.py) 模拟手柄。配图由 [img/gen_figs.py](img/gen_figs.py) 生成。

## 1. 原则

- **外设只能输入和输出**：外设通道碰不到管理、OTA、设置或传输模块，最坏的结果只是"乱按键"。
- **输入只给子应用**：吧唧系统界面不响应外设按键，只有外设的 HOME 键由吧唧保留，用于从子应用返回大厅。
- **所有报文要么是完整状态，要么周期重发**：丢一帧，下一帧就补上，所以链路层没有 ACK 和重传。
- **分层**：换成 SPI、I2C 等传输方式时只替换 L0。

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
| HELLO 内帧（class=1，pid=1，fw=0x0100，buttons_present=0xF30F，name="DIY Pad"） | `01 01 00 16 00 01 00 00 01 00 00 01 0F F3 00 00 00 00 07 44 49 59 20 50 61 64 9E 95` |
| 同上，UART 线上 | `03 01 01 02 16 02 01 01 02 01 01 04 01 0F F3 01 01 01 0B 07 44 49 59 20 50 61 64 9E 95 00` |
| WELCOME 内帧（status=0，minor=0，session=1） | `01 02 00 04 00 00 01 00 39 AC` |
| 同上，UART 线上 | `03 01 02 02 04 01 02 01 03 39 AC 00` |

`tests/host/acc_proto/test_acc_proto.c` 与 `tools/tests/test_acc_proto.py` 校验同一组字节。

## 4. L3 报文

| type | 名称 | 方向 | 说明 |
|---|---|---|---|
| 0x00 | NOP | — | 只给 SPI/I2C 填充用，UART 上收到就忽略 |
| 0x01 | HELLO | 外设 → 吧唧 | 握手 |
| 0x02 | WELCOME | 吧唧 → 外设 | 握手回复 |
| 0x03 | BYE | 双向 | 断开 / 请求重新握手 |
| 0x10 | INPUT_GAMEPAD | 外设 → 吧唧 | 手柄完整状态 |
| 0x20 | HOST_STATE | 吧唧 → 外设 | 输出状态；v1 全 0，只当心跳 |
| 0x70–0x7F | VENDOR | 双向 | DIY 应用载荷，需已握手 |

DIY 外设在 ACTIVE 会话中用 `acc_device_send_vendor` 发送，注册 `on_vendor` 接收。双方仅开放 0x70–0x7F，载荷 0..58 字节。每个方向发送和接收的最小间隔均为 20 ms。手柄、握手、心跳和系统消息独立处理。发送成功返回 0，限频返回 1，未连接返回 -2，参数或传输错误返回 -1。

TinyRT 应用需要 ACCESSORY 权限（512），用 `acc_send(type, buf, len)` 发送。收到 DIY 帧时派发 kind 13，x 是类型，y 是载荷长度，arg 为 0。仅本次事件回调可以用 `acc_read(dst, capacity)` 读取一次，成功返回字节数。容量不足返回 -1，可在同一回调扩大缓冲重试。没有待取数据返回 -2。接收队列可保存八个帧，满时丢弃新帧。应用停止或外设重新握手后丢弃排队帧。

其他类型号保留：吧唧忽略并计入 unknown_type。payload 长度和类型定义不符时整帧丢弃。

![会话报文](img/fig4-session-messages.png)

**HELLO（0x01）**，15 + name_len 字节：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | proto_minor | u8 | 外设实现的次版本号，v1.0 填 0 |
| 1 | class | u8 | 1 = GAMEPAD；其他值吧唧回 status=2 |
| 2 | vendor_id | u16 | 0x0000 = DIY / 未登记 |
| 4 | product_id | u16 | |
| 6 | fw_version | u16 | |
| 8 | buttons_present | u32 | 外设实际有哪些键，位定义同 INPUT_GAMEPAD |
| 12 | axes_present | u8 | bit0 LX，1 LY，2 RX，3 RY，4 LT，5 RT |
| 13 | outputs | u8 | bit0 震动，bit1 玩家灯（v1 只记录） |
| 14 | name_len | u8 | 0..32 |
| 15 | name | 字节 | 只用于日志；吧唧只保留可打印 ASCII，其余替换为 `?` |

**WELCOME（0x02）**，4 字节：`status u8`、`proto_minor u8`（吧唧支持的次版本）、`session u8`（1..255，每次建立连接递增，跳过 0）、`flags u8 = 0`。status：0 OK、1 版本不支持、2 设备类不支持、3 忙。外设收到非 0 的 status 后改为每 1 s 重发一次 HELLO。

**BYE（0x03）**，1 字节 `reason`：0 正常关机、1 错误、2 REHELLO（吧唧没有和你建立会话，请重新握手）。外设收到任何 BYE 后立刻回到 IDLE 并**马上**发一次 HELLO。

**HOST_STATE（0x20）**，4 字节：`rumble u8`（0..100）、`led u8`（bit0..3）、`reserved u16 = 0`。v1 固定全 0。

### INPUT_GAMEPAD（0x10）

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

![连接时序](img/fig5-sequence.png)

### 吧唧侧

![状态机](img/fig8-fsm.png)

| 状态 | 行为 | 离开条件 |
|---|---|---|
| ABSENT | 忽略串口数据，等 RX 上升沿中断；开机时先读一次电平 | RX 连续 10 ms 为高 → WAIT_HELLO |
| WAIT_HELLO | 收帧 | 合法 HELLO 且接受 → 回 WELCOME OK → ACTIVE；其他合法帧 → 回 BYE(REHELLO)，每 100 ms 最多一次，不投递输入；RX 连续 50 ms 为低 → ABSENT |
| ACTIVE | 投递输入；每 200 ms 发一次 HOST_STATE | 见下 |

ACTIVE 中：

- INPUT_GAMEPAD：剥离 HOME 与保留位后，状态变化才投递给子应用；HOME 从 0 变 1 时返回大厅。
- 再次收到 HELLO（外设重启）：先投递"全部松开"，session 加 1，回 WELCOME，保持 ACTIVE。
- 收到 BYE → WAIT_HELLO。
- 350 ms 没收到合法帧：RX 为低 → ABSENT（拔出）；RX 为高 → WAIT_HELLO。
- 1 s 内 CRC 错误超过 20 次 → WAIT_HELLO。
- 每 100 ms 处理超过 50 帧时，多出的直接丢弃。

**离开 ACTIVE 的每一条边，都先向子应用投递一次"全部松开 + CONNECTED=0"**。

### 外设侧（acc_device_session）

- **IDLE**：TX 拉高后每 100 ms 发一次 HELLO。收到 WELCOME OK → ACTIVE；收到非 0 status → 改为每 1 s 一次。
- **ACTIVE**：按 INPUT_GAMEPAD 的规则发送。收到任何 BYE → IDLE 并立即发 HELLO。600 ms 没收到吧唧的帧（HOST_STATE、WELCOME 或 VENDOR）→ 停止输出，回到 IDLE。

最简外设：HELLO 内容固定，可以把编码好的线上字节直接写成常量数组；只需要识别 WELCOME（type 0x02、status 0）和 BYE（type 0x03）。

### 时间常数

| 常数 | 值 |
|---|---|
| RX 高电平判定在位 | 10 ms |
| RX 低电平判定离开（WAIT_HELLO） | 50 ms |
| HELLO 重发间隔 | 100 ms（被拒绝后 1 s） |
| INPUT_GAMEPAD 最小间隔 / 空闲心跳 | 4 ms / 100 ms |
| 吧唧判定外设超时 | 350 ms |
| HOST_STATE 周期 | 200 ms |
| 外设判定吧唧超时 | 600 ms |

### 断开与异常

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

`svc_accessory` 只依赖 acc_proto、svc_apps 的输入接口、app 事件和 BSP，不得依赖 svc_transfer、OTA、设置或管理协议。

子应用侧：订阅 `TINYRT_IN_GAMEPAD`（0x100），处理 `TINYRT_EV_GAMEPAD`（kind 8），格式见 SDK 的 [specs/gamepad.md](../../tinyrt-sdk/specs/gamepad.md)。

![事件映射](img/fig6-guest-event.png)

开发固件可用 EEDB 的 `pad` / `keypad` 注入手柄状态，走与 pogo 手柄相同的 `svc_apps_gamepad()`；链路计数在 EEDB `status` 的 `accessory` 字段里，见 [tools/docs/EEDB.md](../../tools/docs/EEDB.md)。

## 7. v1 不做的事

系统界面的十字键导航；内置手柄反馈（HOST_STATE 只当心跳）；旋钮、传感器等通用输入报文；HID 透传；SPI / I2C 传输；认证加密；多外设。按外设类别自动启动对应应用也不在 v1。

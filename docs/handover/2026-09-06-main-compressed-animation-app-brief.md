# main 压缩动画上位机实现合同

日期：2026-09-06。状态：用户已最终决定“UI/UX、动画完全采用 main，如果传输不支持，请同步修改上位机”。本合同固定使用 main 的协议，不再有待选产品边界。

## 最终实施要求

- 下位机采用 main `f2dce4122837a525c0b93ac95444d2370748e1f5` 的 EEGF 压缩素材与原生 BLE 双 sink 协议；原 EEPA v2-only 不再是本轮运行时要求，不扩展或冒用 EEPA magic/version。
- 传素材以 main `esp32/components/ble_ota/BLE_PROTOCOL.md`、`esp32/tools/ble_ota_proto.py`、`esp32/tools/assets_push.py`、`esp32/components/svc/svc_assets.c` 为权威，发送 `EENV(64 bytes) + EEGF bank`，START 必须明确 target=1，禁止省略 target 导致进入固件升级 sink。
- Service UUID `5377e411-0c9d-42a7-194b-5e8c71d23a6f`；CTRL `5377e412-0c9d-42a7-194b-5e8c71d23a6f`（Write/Notify）；DATA `5377e413-0c9d-42a7-194b-5e8c71d23a6f`（Write / Write without response，DATA 分片使用后者；以 ble_ota.c 属性为准）。此链路按 main 不要求 OS 配对，不能强制套用旧 owner/rebind 前置条件。
- START `[01,u32 total_length,01]`，total_length 含 EENV；DATA 为纯字节片，片长 `min(MTU-3,480)`，逻辑块 32768 字节。每块 VERIFY `[04,u32 block_length,u32 crc32]` 成功且 received 确认后继续；ACK 为 `[u8 opcode,u8 ok,u16 err,u32 received]`，共 8 字节。FINISH `[02]`、ABORT `[03]`；具体恢复规则以 main 实现为准，不能沿用旧 EEPW QUERY 五分钟续传。
- 普通上传不自动发送 ERASE；明确的用户删除/清空操作与上传分开，失败不能偷偷清掉已提交素材。
- EENV：`EENV` magic，offset4 kind（1=静态图、2=动画），offset8 name[48]（最多47 UTF-8字节，保留完整字符并 NUL 终止），其余字节零。编码布局详见下文 EEGF 表。
- 新上位机可保留旧固件静态/EEPA 路径，但须根据实际服务发现分流；main 设备不宣称支持旧 EEPA 接收或重绑协议。
- 默认静态素材使用单帧 zlib EEGF；动画至少支持 main zlib EEGF；MJPEG 的硬件限制和实现状态明确说明，不能在没有正确编码器时生成伪 MJPEG。
- 两端必须共享独立 EEGF/EENV fixtures、长度与 SHA256，并验证 header、offset/length、delay、解压结果及传输 ACK/CRC/错误处理。旧 EEPA fixtures 不覆盖。
- 上位机可以开始实际整改、测试和构建；无需等待前面那轮兼容性选择。涉及手机设备的安装与实机验证另行由当前主任务协调，不能擅自触碰挂坠 flash。

## 基线

- 固件工作树：`C:/Users/landin/Desktop/kingham/EEBadge-fw-integration-main-dev`。
- 固件合并前 HEAD：`5cec7746689cb6ec81bcd0ff8170edbc12e006ed`；工作分支 `codex/integrate-main-dev-hybrid`。
- 正在合并的 main：`f2dce4122837a525c0b93ac95444d2370748e1f5`，`UI: 完善整体框架，加入用户操作`。
- 用户指定的上位机任务：`01a0729d-4e1e-7650-a511-bddaff0e59ce`，工作目录 `C:/Users/landin/Desktop/kingham/EEBadge-APP`，当前 `main` / `c815566`；源码目前包含 Wallpaper Transfer v1。
- 此前已验证的 raw-v2 上位机是另一份工作树：`C:/Users/landin/.codex/worktrees/raw-v2-app-plan/EEBadge-APP`，分支 `codex/uncompressed-animated-wallpaper-app-plan`，HEAD `5f7b5ddab17b094a7be0c3e568dddfe97e7fef48`。
- 不要把指定上位机任务的目录误认为已包含 raw-v2 实现；先比较，保留用户未提交修改，不进行 rebase、历史改写或 force-push。

## 用户已明确的产品方向

下位机展示方式和 UI/UX 使用 main 的 Home/Wallpaper、动画展示页、三位置 Sheet、Menu Host、统一 KEY 返回、锁定与素材管理。用户同时要求直接使用 main 的压缩动画，并通知上述上位机任务整改。

用户最终指令已取代前面 EEPA-only 限制。新固件不承诺旧上位机兼容；上位机应按发现的服务区分新旧协议。

## 三个不同的版本概念

| 名称 | 标识 | 含义 |
| --- | --- | --- |
| EEPA package v2 | `EEPA`，offset 4 为 u8 version=2 | 历史分支的未压缩动画包，禁止压缩、padding 和尾随字节 |
| Wallpaper Transfer v2 | `EEPW`，帧头 version=2 | 历史 raw-v2 上位机使用的传输帧、窗口、状态、完整性校验和 owner 会话 |
| main EEGF bank v2 | `EEGF`，offset 4 为 u16 version=2 | main 的压缩素材容器，格式 1 为 MJPEG，格式 2 为 zlib(RGB565_LE) |

三者不能因为都写着 v2 就互换。现有 Transfer v2 BEGIN 明确指定 media kind=2（EEPA），Capabilities 也固定 EEPA version=2；不能将 EEGF 字节塞进现有 EEPA BEGIN，或悄悄改 reserved 字段后宣称兼容。

## main EEGF v2 的已核实字节布局

来源均固定为上述 main 提交：`esp32/components/gif_player/include/gif_bank.h`、`gif_bank.c`、`gif_player.c` 和 `esp32/tools/eegf.py`。

所有整数为 little-endian，无 native struct padding。

| 偏移 | 大小 | 字段 |
| --- | --- | --- |
| 0 | 4 | ASCII `EEGF` |
| 4 | 2 | version=2 |
| 6 | 2 | format：1=MJPEG，2=zlib(RGB565_LE) |
| 8 | 2 | 帧数 N |
| 10 | 2 | width |
| 12 | 2 | height |
| 14 | 2 | 解码后 stride，main 编码器为 width*2 |
| 16 | 4 | max_enc，最大编码帧长度 |
| 20 | 2*N | 每帧 delay，单位毫秒 |
| 20+2*N | 4*N | 每帧 offset，相对 payload 起点 |
| 20+6*N | 4*N | 每帧编码 length |

- payload 起点：`align_up(20 + 10*N, 64)`。
- 每帧独立编码，下一帧 offset 对齐到 64 字节。表后及每帧尾部 padding 为零，最后一帧也补齐；这与 EEPA 禁止 padding 不同。
- RGB565 数值：`((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3)`，序列化为 little-endian u16。
- zlib 路径使用 zlib wrapper，main 编码器压缩等级为 9；不是 gzip，也不是裸 DEFLATE。解压后字节数必须等于 height*stride。
- MJPEG 路径每帧为独立 JPEG；main Python 编码器默认 quality=85、`optimize=False`、4:2:0（`subsampling=2`）。main 注释记录硬件解码器不支持其测试中的 optimized Huffman 流，不能任意换编码参数。
- main GIF 工具先处理 GIF disposal/透明度合成，再 crop/pad；默认白底。gif 动画的零时长帧会被编码器替换为 100ms；静态图片也可编码为一帧 zlib EEGF，delay=100ms。
- main EEGF 容器没有 EEPA 的逐帧 CRC/header CRC 字段。传输完整性和提交校验须由最终选定的传输协议定义，不能声称已有 EEPA fixtures 可以验证 EEGF。
- 现有 main parser 的可接受数值不等于我们已冻结的上传资源上限；总字节数、帧数、时长和解码预算需固件完成整合后明确公布。

## 必须交付的实现与验证

1. 完成 Dart/平台 zlib EEGF 编码及静态/动画导入，遵守上述布局和 RGB565_LE；使用实际服务发现路由传输。
2. 实现 main START/DATA/VERIFY/FINISH/ABORT 和错误处理，兼容既有 GATT 实现，禁止自动 ERASE 或触发 firmware sink。
3. 两端共享 fixtures 与 SHA256，验证 header、目录、时长、解压像素、CRC/ACK。默认编码器不同的合法 zlib 输出不要求在所有输入上压缩字节相同，但固定 conformance fixtures 必须逐字节一致。
4. 运行实际测试、analyze、构建并返回提交、改动文件和未验收范围。手机安装、BLE 实传、播放与重启恢复未包含在本轮代码验证中。

布局采用 main 16 MiB 双 2 MiB OTA 槽/11 MiB 素材区，32 MiB 双 4 MiB OTA 槽/23 MiB 素材区；可用单项容量受 asset_store 目录和已有素材占用影响，不能仅凭分区总大小承诺可上传容量。

# main BLE 与压缩动画实机验收

## 版本和设备

- 合并提交：`ccc6274744b9730e20399196b72223dc3301a281`，main 基线 `f2dce4122837a525c0b93ac95444d2370748e1f5`。
- 实际通过连接与上传的固件：`d9c355f8f47dfd28a87d5a0d316ed809e2ca1fa0`。
- APP：`5115e118ea485be519669b9de906a725d3295baa`，手机安装包 SHA256
  `83343497152de442cb2f4b43507696011ca714d90356e189416378923ffc77dc`。
- COM4：ESP32-S3 rev0.2、16 MiB flash、8 MiB PSRAM，AXP2101，使用 eebadge_v1。
- 本次按用户及 Pet 任务确认的隔离临时分区验收：factory `0x10000+0x200000`，
  main NVS `0x210000+0x4000`，storage `0x220000+0x4f0000`。
  临时 NVS/storage 均处于原 Pet factory 内，没有修改仓库中的量产分区表。

## 连接问题与修正

`ccc6274` 两次手机连接均出现 LE Set Data Length（OGF 0x08 / OCF 0x0022）
等待 ACK 约 2 秒超时，继而 NimBLE host reset。第二次手机尚未完成服务发现、
也没有主动关闭连接，排除了将问题仅归因于 APP GATT 校验后主动断开的解释。

锁定 IDF v5.5.4 的 `ble_gap_event_connect_call()` 已在应用连接回调后自动请求 DLE，
应用 `ble_ota_tune_conn()` 还请求一次。`d9c355f` 仅去掉应用重复 DLE 请求，
保留 main 的 PHY、连接间隔、GATT、UI 和传输协议。该单变量修改后，服务发现、
订阅、MTU 517、2M PHY 和后续三次真实上传成功，日志未再出现同类 HCI 超时。
控制器内部未加追踪，不能进一步断言超时涉及的底层竞争机制。

固件 Suite all：10 组通过。V1/S3 均构建通过，manifest 与 `d9c355f`、源码摘要一致。
V1 app 1,970,176 bytes，SHA256
`ca89ffb46da4d6494d465b0dd800c3489b9b178d8f5866c6f4d69cca941ddd50`。
S3 app 1,904,640 bytes，SHA256
`701ccca6d3d9280395ed00251bf3712043b41e67358dc48f4ee25a327cce2797`。
首轮构建遇到 Windows GBK 输出编码异常，设置进程级 Python UTF-8 后构建通过，
没有修改固件源码或工具链来绕过编译检查。

## 已完成实机项目

| 项目 | 固件记录 | 结果 |
|---|---|---|
| 服务发现与订阅 | main UUID/属性匹配，MTU 517，2M PHY | 通过 |
| 静态图 | slot 0，bank 192576 bytes，总传输 192640 bytes，4032 ms，0 retries | FINISH ESP_OK；用户确认显示正常 |
| 12 帧动画 | slot 1，bank 93056 bytes，总传输 93120 bytes，1934 ms，0 retries | FINISH ESP_OK；用户确认 01–12 正常循环 |
| 动画节奏 | 466×466，12 帧，稳定循环目标 1200 ms、实际 1199 ms，late 0，平均解码约 21.3 ms | 稳定循环记录通过；首圈启动统计单独为 1099 ms |
| 高细节动画上传 | slot 2，bank 1176960 bytes，总传输 1177024 bytes，23467 ms，0 retries | FINISH ESP_OK；不能算作中途取消通过 |

用户通过主页壁纸长按进入 main 动图页确认播放。素材上传成功后仍按 main 交互操作，
不通过固件私有控制接口切换显示。

## 明确未完成

Pet 任务收到用户开始验证指令后，APP 主动结束当前验收并交还设备。以下项目仍待测：
中途取消、手机关闭蓝牙后的断连恢复、后台传输、main 重启后的素材恢复、删除与更全面的
生命周期验收。临时布局没有 OTA 槽，本次也未验证量产双 OTA 布局或固件 OTA。
高细节动画在取消操作之前已经 FINISH，不能用它替代取消用例。

## 动画只读回收

APP 请求在最终交接窗口回收两个 bank，供离线核对像素与帧时长。两次 read_flash 均成功，
没有为了读取而擦写素材。

| bank | 读取绝对地址 / 长度 | SHA256 |
|---|---|---|
| slot 1 | `0x251000` / 93056 | `7c906b7a54976bd3a9ab39f24f670762794e7ead00b97ad6168579778e797e62` |
| slot 2 | `0x268000` / 1176960 | `6f5a742eb6dcbb9241a7f7d7cbc60ccc4289ff36ee710cf91832b5205da7c251` |

slot 1 手机 bank 与同源 GIF 的 Python oracle 压缩长度分别为 93056 和 93440。
APP 离线逐帧解压比对已完成：12 帧均为 434312 bytes RGB565，逐字节一致、0 差异像素，
12 帧 delay 均为 100 ms。FW 任务另核对比对记录中的全部帧 SHA256 和 delay 一致。
长度差异仅在压缩表示与对齐后的大小，不是像素差异。slot 2 的 12 帧也均可完整解压为
434312 bytes、delay 100 ms；没有原始压力测试 GIF 离线参考，未声称其逐像素符合。
完整比对记录保存在 APP 工作树忽略目录
`artifacts/hardware-acceptance-2026-09-06/readback-comparison.json`。

## Pet 恢复与释放

APP 明确确认无活动传输并交还 COM4/BLE 后，FW 停止被动日志，回收 bank，随后只恢复：

| 恢复文件 | 原地址 / 长度 |
|---|---|
| bootloader | `0x0` / `0x8000` |
| partition table | `0x8000` / `0x1000` |
| factory | `0x10000` / `0x700000` |

三段写入均通过 esptool 哈希校验。恢复后、启动前，对 **全部 16 MiB** 执行只读
`verify_flash --diff no`，与原备份 digest 完全一致，覆盖恢复区及原 NVS、phy、pet_save、
content_a/content_b、pet_recovery。原保护区全程没有写入或擦除。
原备份 SHA256：`0aa3ccf53a5e0215c05cfbb8db1cb9c3a9f1d10e128213cfc73af7c53e653cc5`。

随后启动确认项目 `eebadge_pet`、版本 `026cd7f`，PMIC/IMU/audio 初始化完成，
`app_main` 返回；身份 `missing=1` 保持原状，没有初始化身份或修改其密钥。
启动检查后全部 FW monitor 已关闭，COM4/BLE 正式释放，并已通知 Pet 任务
`01a07074-a610-77b2-b6c1-079ebf12a0b2` 可继续其 `8402867` 验证。
整片比较发生在 Pet 启动前，后续 Pet 正常运行的合法写入不属于本记录的比较窗口。

证据、备份和 bank 位于本工作树忽略目录 `esp32/.cache/hardware-main-pet-20260906/`：
`main-d9c355f-runtime.log`、`pet-restore-flash.log`、`pet-restored-full-verify.log`、
`pet-restored-runtime.log`、`readback-slot1.eegf`、`readback-slot2.eegf`、`status.json`。
原始备份另保留于 APP 工作树 `artifacts/hardware-acceptance-2026-09-06/`。
本报告不提交这些镜像、日志、缓存或密钥。

# main BLE 与压缩动画实机验收

前半记录第一轮；第二轮补测及最新设备交还状态见文末。两轮使用各自的新快照恢复，
第二轮没有回滚至第一轮的旧 Pet 状态。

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

## 第一轮结束时未完成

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

## 第二轮补测与最新交还

用户要求继续剩余验收后，Pet 明确释放设备，当前固件为 `8402867`，且用户已有新探索
进度。FW 重新只读备份全部 16 MiB，核实应用版本及原分区表，再执行整片摘要校验。
第二轮唯一恢复快照为 `pet-current-8402867-full-16mb.bin`，SHA256：
`01d4fda00354841f530912785455fe9d9eaef38b312d415401ae6421c03cedac`。
所有 Pet 恢复文件仅从本轮新快照生成；旧目录仅复用已验证的 main `d9c355f` 镜像和
临时分区表。隔离布局与原保护区禁写约束不变，切换后保护区摘要再次匹配新快照。

### 补测结果

| 项目 | 证据与结论 |
|---|---|
| 应用内中途取消 | 总长 1177024 bytes，在已接收 bank 720832 bytes 后 aborted，无 slot commit；通过 |
| 取消后完整重传 | 同一素材提交 slot 0，FINISH ESP_OK，17975 ms，0 retries；通过 |
| 后续完整上传 | slot 1：21397 ms，slot 2：20412 ms；两次均 1177024 bytes、ESP_OK、0 retries |
| 受控重启目录恢复 | 停止传输后仅复位一次，启动 `d9c355f`，恢复 3 个 anim：相对 `0x001000`、`0x121000`、`0x241000`，各 1149 KiB，app_main 返回；目录持久化通过 |
| 通知栏取消 | 动态通知排序与传输完成竞态导致没有可靠的中途取消证据；未通过验收，不等同已确认产品故障 |
| 实际手机蓝牙断连 / 后台传输 | 自动化前置守卫退出，没有执行实际蓝牙关闭或完成对应场景；仍待测 |

重启窗口没有等待人工播放，只证明启动时目录恢复，不能扩大为完整重启显示验收。
删除、完整物理生命周期、量产布局和固件 OTA 仍不在已完成项内。

压力素材的离线参考也已补齐：APP 重新提取同 SHA256 原始 GIF，第一轮 slot 2 读回
bank 的 12 帧与 pinned Python oracle 逐帧逐字节相同，所有 differing_bytes=0，delay 一致。
原 GIF SHA256 为 `5f87c5ac3f8258697fa74536b5aef55e804f4396b7f1cd56bde1da5c535e5227`，
读回 bank 仍为 `6f5a742eb6dcbb9241a7f7d7cbc60ccc4289ff36ee710cf91832b5205da7c251`。
证据为 APP 忽略目录中的 `stress-readback-comparison.json`；FW 已读取并核对该记录。
这补齐了第一轮压力素材缺少参考像素结论的限制。

### 恢复与交接

Pet 请求回收后，APP 在安全边界明确交还，无活动传输。FW 完成上述一次受控重启检查后，
只恢复第二轮新快照的 bootloader `0x0+0x8000`、table `0x8000+0x1000`、factory
`0x10000+0x700000`，三段写入哈希校验通过。启动前对全部 16 MiB 执行只读比对，
与本轮新快照 digest 完全一致；原 NVS/phy/save/content/recovery 全程未写未清除。

随后确认 `eebadge_pet` / `8402867` 正常启动、app_main 返回，身份 `missing=1` 保持原状。
全部 FW monitor 已关闭，COM4/BLE 正式释放，并直接通知 Pet 可继续其新修复验证。
本轮没有恢复旧 `026cd7f` 快照，没有回滚本轮备份前用户的新探索进度。

第二轮证据单独位于忽略目录 `esp32/.cache/hardware-main-pet-20260906-round2/`：
`plan.json`、`main-runtime.log`、`main-restart-runtime.log`、`pet-restore-flash.log`、
`pet-restored-full-verify.log`、`pet-restored-runtime.log`、`status.json` 及本轮新备份。
本轮未修改运行固件源码；实际测试固件仍为 `d9c355f`。

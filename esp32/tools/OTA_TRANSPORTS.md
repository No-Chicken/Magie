# 固件 BLE/USB 升级、版本与容量

Settings → 传输通道选择 BLE 或 USB，再进入升级接收页。选项成功保存后生效，接收中不允许更换；恢复设置默认 BLE。页面等待文字与所选通道一致。Settings 图标 U+E622，绿色 #1E8E3E，沿用原字库生成流程。稳定配置编号为 BLE=0、USB=2；旧 Wi-Fi 编号 1 保留，读取时回退 BLE，不删除已有配对绑定。

首版新增 USB 仅接收签名固件 `.bin`，不支持应用包或素材；应用包与素材仍走现有 BLE 脚本。BLE/USB 选择枚举和会话校验接口供后续应用传输复用。旧 BLE 固件、素材协议继续兼容。

## 操作

```powershell
# BLE：首次连接配对，已绑定电脑省略 --pair
python tools/ota_push.py build/eebadge.bin --transport ble --pair
# USB：当前原生 USB Serial/JTAG，指定设备串口
python tools/ota_push.py build/eebadge.bin --transport usb --port COM12
```

脚本按需加载依赖，USB 需要 pyserial，BLE 需要 bleak。USB 不使用无界 flush，整帧发送有总截止时间，ACK 通过魔数/序号/CRC 匹配，容忍同端口普通日志。只有停在接收页才开放 USB 写入。BLE 与 USB 共用放大镜、搜索动效、连接提示和传输状态界面，等待文字按通道显示；等待连接均为 120 秒，超时后可立即取消或等待 5 秒自动返回。BLE 首次配对窗口仍为 120 秒。

每个通道共用总长度、会话、偏移、块 CRC、重复块、取消、签名校验、启动槽切换流程。镜像不完整或验签失败不切换启动槽；提前 FINISH 会释放写入句柄，允许重新 START。离开页面关闭适配器，超时清理失败会话。

## 设备模块版本

固件版本单源 `esp32/VERSION`，TinyRT 为 `esp32/tinyrt/VERSION`，SDK 为 `esp32/tinyrt-sdk/VERSION`；当前三项均为 0.0.1。ESP-IDF/LVGL 取实际构建依赖版本，仅供开发者 API 查询，不在用户版本页展示。Settings 版本信息行下方显示固件版本，点击查看固件、TinyRT、SDK 三项，不列游戏子应用。

生产 UI 与传输命令共用 `svc_device_info_get()` / `svc_device_info_json()`，返回 schema 1 JSON，字段为 `firmware`、`tinyrt`、`sdk`、`esp_idf`、`lvgl`、`build`、`transports`。SDK 表示该设备固件构建绑定的 SDK；`build` 是 ELF 摘要前 16 个十六进制字符。BLE 管理命令 `GET_DEVICE_INFO=0x1e`；USB `EEOT` 帧 `INFO=7`。设备开放相应接收入口后可查询，BLE 仍要求认证。

```powershell
# 查询，不发送镜像；已绑定的 BLE 电脑可省略 --pair
python tools/ota_push.py --transport ble --info --pair
python tools/ota_push.py --transport usb --port COM12 --info
```

## 容量

16 MB Flash，双 3 MiB 固件槽，5 MiB 素材，4992 KiB 应用包库（目录 8 KiB＋数据 4984 KiB），64 KiB 应用 NVS。最终 BLE/USB+AOT 签名镜像 `0x2A1000`，即 2,756,608 B（约 2.63 MiB），每槽余 389,120 B（380 KiB）；后续改动以新构建报告为准。本版保留原布局：ota_0/ota_1 位于 0x10000/0x310000，storage 位于 0x610000，app_packages 位于 0xB10000、大小 0x4E0000。签名填充按 64 KiB，因此未签名代码尺寸减少量不等于最终传输文件减少量。

字库保留原未压缩格式和用户导出的原图标；固件采用 `-Os`、静默断言格式和 Log V2，并保留验签与回滚。字库外置仍需设计与固件版本绑定、缺失恢复及回滚；当前未采用。

## 图片、GIF、游戏包容量

使用当前工具默认编码，静图 466×466 zlib RGB565，动画 336×336 MJPEG quality 85。每项按 4 KiB 分配，公共素材目录最多 16 项。

| 样本 | 编码 bank | GIF 帧数 | 空 5 MiB 区同类数量上限 |
| --- | ---: | ---: | ---: |
| demopic1 / 2 / 3 | 79.3 / 95.6 / 73.3 KiB | — | 16（条目限制） |
| dog1 | 127.1 KiB | 14 | 16（条目限制） |
| dance | 2716.1 KiB | 120 | 1 |
| cat1 | 1267.1 KiB | 80 | 4 |
| anim | 1112.1 KiB | 38 | 4 |

三张图片＋dog1＋dance＋cat1 占约 4.270 MiB；全部七项约 5.359 MiB，超出 5 MiB。实际容量取决于分辨率、帧数、画面内容和编码，删除后还可能产生碎片。现板的 anim 是较大的历史 bank（1,780,736 B），迁移保持其原字节，不重新编码。

NES 示例包实文件约 72–186 KiB。最大样本按扇区分配 188 KiB，16 个此量级包约 2.94 MiB，4984 KiB 数据区可以容纳，并留一个此量级更新临时包空间。未找到 Mario 实包，不承诺大小或运行兼容性。单包仍上限 2 MiB；原子更新同时保留新旧包，原包库可保留两个完整 2 MiB 包及目录，支持最大包原子替换所需的新旧同时存在；若库中还有其他包占用空间，仍需按实际空闲连续区域检查，不能只看总容量。

因此本版保留原 5 MiB 素材和 4992 KiB 应用库，不缩减应用更新空间。未来大游戏需以打包产物和峰值更新空间重新评估。

## 当前布局与未来安全迁移

本版继续使用原 3 MiB 双槽布局；升级 `.bin` 无需修改分区表或搬移素材、包、NVS。系统 NVS 位于 0x9000，应用 NVS 位于 0xFF0000。更早的 9 MiB 素材布局迁移应参照 `TINYRT_MIGRATION.md`，不能把旧设备布局一概当成当前布局。

`ota_layout_migration.py` 支持精确的 **3 MiB ↔ 3.5 MiB** 布局间双向离线检查/导出，`--target-layout 3-mib` 可从 3.5 MiB 备份导出迁回当前布局的数据，`--target-layout 3.5-mib` 为扩槽方向（默认）。只支持代码声明的精确布局；已处于原 3 MiB 布局的设备无需运行迁移。若将来重新评估扩槽，必须 USB 读取完整 16 MiB 备份，核验实际分区表，再验证素材/包目录 CRC、摘要、边界及目标容量。该备份含绑定、存档等私人数据，应留在本地、避免进入 Git 或发布包。

```powershell
# 从 3.5 MiB 布局备份导出迁回当前 3 MiB 布局的素材与包库
python tools/ota_layout_migration.py build/board-before.bin --target-layout 3-mib --new-partition-table build/partition_table/partition-table.bin --export-dir build/layout-return
```

工具不烧录，不产生可直接部署的合并镜像。指定的目标分区表必须精确匹配所选布局；迁回 3 MiB 时会把素材/包库恢复至 0x610000/0xB10000，包库恢复 4992 KiB。其 3.5 MiB 目标布局把素材从 0x610000 搬至 0x710000、包库从 0xB10000 搬至 0xC10000 并缩至 3968 KiB；不是当前生产布局。目录相对偏移保持不变，部署仍需有效的新布局宿主、双槽及 otadata 启动选择，回读核对数据摘要并冷启动核验素材、包、设置、绑定。旧布局固件不能直接充当新布局回滚镜像。

普通 BLE/USB `.bin` 协议不能迁移分区。未来迁移固件本身必须装得进旧槽；分区表、bootloader 和数据搬移均需考虑断电恢复，不执行整片擦除。正式发布前设置构建大小门槛，USB 备份/恢复作为失败兜底。参考 [ESP-IDF OTA 文档](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)。

## 验证

主机：`tools/ui_tests/run.cmd`、`python -m unittest discover -s tools/tests -p test_ota_transports.py`、BLE 配对回归和离线迁移工具回归。Windows 仿真截图包含 Settings、BLE/USB 选择、USB 等待与版本详情页；仿真不能替代硬件验签、断连与重启测试。

## 本版实际占用

签名镜像为 2,756,608 B（2.63 MiB），3 MiB 槽余 389,120 B（380 KiB）。移除 Wi-Fi 后比此前 0x301000 签名测试镜像减少 393,216 B（384 KiB），比较包含新增版本页、版本服务及文字变更。

| 项目 | 链接结果占用 |
| --- | ---: |
| 五字号 CJK 文字字库 | 1,390,991 B（1.33 MiB） |
| 自定义图标字体（含设置和配对） | 97,516 B（95.2 KiB） |
| LVGL 代码及其内置数据 | 约 275 KiB |
| TinyRT WAMR（含 AOT）代码与常量 | 约 79 KiB |
| UI 页面代码 | 约 42 KiB |

以上来自 map 的组件/目标文件统计，签名镜像还包含 BLE、驱动、加解密、其他组件、镜像头与签名对齐；表格不是完整加总。字库目前为未压缩 4bpp；没有手改原导出的图标字形。

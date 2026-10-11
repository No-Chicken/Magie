# TinyRT Flash 扩容

用户要求将本板公共素材区缩到5 MiB，把新增空间用于可安装应用。2026-10-02按首个预发布版本0.1.0统一包、store与BLE schema为1；尚未发布兼容承诺，因此旧内部布局不保留兼容分支。完成本轮硬件与人工游戏体验验收后，再将三个仓库依次合入main并发布。

## 布局与分配

16 MiB Flash 中，前 64 KiB 系统区、两个 3 MiB OTA 槽的位置和大小保持原有定义。`storage` 位于 `0x610000`，大小改为 `0x500000`；`app_packages` 位于 `0xB10000`，大小 `0x4E0000`（4992 KiB）；`app_data` 仍为 `0xFF0000` 的 64 KiB NVS。

包库前两个 4 KiB 扇区保存交替提交的目录，包数据可用 4984 KiB。目录最多 16 个应用；每个完整 `.trpkg` 最多 2 MiB。包按 4 KiB 向上取整，占用连续区间，首次适配空闲区间；卸载释放区间供下一次安装擦写。更新和同版本损坏修复都在另一个空闲区间接收并验签，成功后原子切换目录。空间或连续区间不足时明确返回 `NO_SPACE`，保留旧应用；本次不引入自动搬移或压缩。

当前目录使用`TRDIR001`、format=1，80字节记录中保存包起始offset（相对包库，4 KiB对齐），长度决定区间大小。验证边界、重叠和重复ID。旧三槽目录曾使用相同magic/数字，slot语义完全不同；core没有旧解码器，不自动格式化。旧设备先备份和导出历史包，再按部署方案清空重建包库。当前`TRPKG001`/format1使用256字节头与16字节section表，旧直接载荷包及旧内部section格式号都需重建。Guest ABI仍为1，RAM配额独立于Flash容量。规格见[store](../../esp32/tinyrt/specs/store.md)和[package](../../esp32/tinyrt/specs/package.md)。

## 管理协议与服务

管理协议为版本1、256字节逻辑消息和旧 LIST 的最多两个记录语义。新增能力位 `TINYRT_CAP_PAGED_LIST=16`、操作码 `TINYRT_OP_LIST_PAGE=0x18`。请求为 `kind:u8`（0 正常、1 隔离）、`offset:u8`、`generation:u64LE`；第一页使用 offset=0、generation=0。响应为 `generation:u64LE,total:u8,offset:u8,count:u8` 后接最多 3 条 info72。后续页必须匹配当前目录 generation，否则返回 CONFLICT。客户端只有限重试整个目录，并检查顺序、数量、游标和 generation。旧 LIST 在超过两个记录时返回 NO_SPACE，不能静默截断。

core 提供读取清单 generation 的 API，manager 转发。这里的 generation 是当前 store 生命周期内的 opaque revision，目录提交或 RAM 隔离成员变化均递增；它与 Flash 目录的提交代数不同，空白库允许为零，溢出时拒绝回绕。service/UI 使用 `TINYRT_STORE_MAX_APPS`，审计增长后的堆栈。SDK从HELLO能力位选择分页；当前section包安装与70/248字节schema1 APP_INFO要求PACKAGE_SECTIONS位64，RUNTIME_INFO格式位仅1。包大小按HELLO实际上限校验；旧内部包协议行为不再支持。

## 迁移边界

新的固件拒绝把旧 9 MiB storage 的后部当成包库写入。分区表必须与 BSP 新布局严格匹配。迁移检查工具只读取备份镜像，校验旧布局、EEAS 目录和已提交素材边界，确认素材是否能放入 5 MiB，导出旧TinyRT包供历史留档并给出明确报告；旧包须用源码/资源和当前SDK重新编译签署；不能把不适配的数据悄悄截断。

普通 BLE OTA 不负责分区迁移。本次先完成代码、离线迁移检查、主机测试与固件构建；设备上的持久迁移需有完整备份和明确烧录步骤，测试报告必须区分此前 BLE 实机验证与这次扩容验证。

## 验收

- 小包不再各占 296 KiB；16 个包能够列出、查询和卸载，第 17 个被拒绝。
- 单包 2 MiB 边界、多个大包、空间不足和碎片情况有测试。
- 更新断电、目录损坏、非法区间、隔离包和版本冲突保留既有保护。
- 多页正常/隔离目录、目录切换、恶意或畸形响应均有测试。
- 新旧分区识别、5 MiB 素材边界和旧数据迁移检查有测试。
- core、SDK、产品依次验证、合并并推送 `main`，SDK 合同锁定已提交 core，产品锁定两个 submodule。

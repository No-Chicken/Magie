# TinyRT 开发者交付验收计划

用户要求：另一个开发者拿到干净整机 `.bin`，烧录后只传输独立游戏 `.trpkg` 即可游玩；设备可删除应用，电脑/后续手机能够查询空间、完整应用身份及发布者标识。通过测试后将三个仓库合入现有 `main`，交给其他审阅者检查。

当前版本0.1.0仍为开发预览；factory、SDK、固定Windows runner/wamrc和示例包仅在本地准备，尚未对外发布。人工游戏体验及本轮硬件有限验证完成后，才能按core→SDK→产品顺序合入main并发布v0.1.0。此前的测试数量属于当时证据，不自动覆盖本轮格式重建。

## 本轮接口约定

- Flash：公共素材 5 MiB，包库 4992 KiB（目录 8 KiB、包数据 4984 KiB），存档 NVS 64 KiB；最多 16 个应用，单包 2 MiB，4 KiB 连续区间分配。
- Guest ABI=1；包格式1为`TRPKG001`头加section表，store格式1为`TRDIR001`可变区间目录，BLE schema=1。预发布阶段旧内部直接载荷包/section格式号/三槽目录完全不兼容，旧产物需重建，旧媒体需按部署流程清空重建。新增ABI导入要求匹配宿主。
- `draw_rgb565(x,y,w,h,ptr,len)`：仅 render，需 DRAW；每帧最多一张图，源尺寸最多 256×240，len 必须等于 w*h*2，RGB565 little-endian，无缩放。检查屏幕范围、乘法及 Wasm 地址，然后复制到宿主持有的 frame payload；不得留用 guest 指针。
- `draw_rgb565_scaled(x,y,dst_w,dst_h,src_w,src_h,ptr,len)`：DRAW/render，源图最多256×240，目标完整落在画布内；Host floor最近邻缩放，与unscaled合计每帧一张图。
- `asset_read(offset,ptr,len)`：init/event只读当前包resources，每次≤4096字节；无通用私有文件API。
- KEY1事件6：x=1，y=1按下/0释放，arg=0；init以mask64订阅，与触摸生命周期56合用120；CANCEL清所有按住状态，长按保留Host返回。
- `runtime_backend()`：0=classic，1=AOT，无额外权限；Guest仅据此选择有界计算批量。
- `draw_skip()`：仅 render、需 DRAW、当次尚无任何命令时使用；本次不发布新帧，保留之前显示内容。之后再绘图是错误。
- `clock_interval(ms)`：需 CLOCK，仅 init/event，可选 1..1000 ms，默认 100 ms；拒绝零、负数和越界。宿主在回调完成后计算下次 deadline，每次只调一次，不用补帧循环追赶。每次调用仍受原 100000 指令预算限制。
- runtime/manager 提供当前 clock interval 的只读接口；draw_skip 用输出 frame.count=0 表达，服务不提交空帧。旧 guest 输出与原流程一致。
- 可玩 NES 示例采用自行生成、可分发的 NROM 游戏，真实执行固定 CPU/PPU；已有 N1 诊断例继续保留。新示例按帧提交画面，触摸输入必须经过 NES 控制器/ROM。记录包、ROM、Wasm大小以及实际设备帧率，不用桌面耗时替代设备数据。

## 管理与删除

- `LIST_PAGE=0x18`、HELLO capability 16：沿用扩容方案的 10 字节请求和最多三条记录回复；generation 为 RAM 隔离变化也会递增的 opaque revision。
- `STORAGE=0x19`、capability 32：空请求，回复布局见最终 BLE 协议；包含包库总/数据/原始包/对齐占用/空闲/最大连续空间、数量上限及使用量、应用 NVS 容量、RAM 统计有效标志。临时包接收期间返回 BUSY，避免把暂存空间当成可用容量。
- `APP_INFO=0x1A`、capability64：70字节请求`u16 schema=1 + identity68`，248字节schema1回复，包含info72、标题、政策、Wasm/AOT/resources尺寸、实际后端及兼容信息；旧68/164布局删除。只输出已验证健康包的元数据，损坏包仍用隔离列表标明，不信任未验证头。
- `RUNTIME_INFO=0x1B`、capability64：空请求、136字节schema1回复；package_formats只含格式1位（1）。未开启AOT时全部AOT/profile字段为零。权威字段见[包规格](../../tinyrt/specs/package.md)与[store规格](../../tinyrt/specs/store.md)。
- 手机/网站用 app_id/version/whole SHA-256/key_id 匹配官方或第三方目录。设备不依据自报标题或 ID 前缀认定“官方”，未知应用仍可显示本地已验证身份。
- 本地删除使用 `svc_apps_uninstall(identity,request_id*)` 异步请求和对应状态查询；UI 显示选中应用标题与删除存档提示，二次确认，按 request_id 匹配结果。BLE UNINSTALL 仍要求完整身份，过期身份不能删除已更新应用。

## 交付和验证

- [x] core 扩容、分页、统计、像素边界、跳帧和时钟测试通过。
- [x] SDK 与手机协议单元测试、实例编译和签名通过。
- [x] UI 删除确认/取消/失败/多应用导航与像素画布主机测试通过；刷新全部五字号字体。
- [x] 生成不预装子应用、不带测试串口、带明确应用信任配置的工厂镜像；打包工具只读构建产物，不读取或混入设备备份/配对记录/私钥。
- [x] 记录工厂镜像烧录地址、目标板、版本、SHA-256、游戏包及安装命令。整机 factory.bin 与仅供 OTA 的 application.bin 明确区分。
- [ ] 设备测试使用经核对的备份和具体烧录范围；本轮尚未确认的硬件写入必须在产物和恢复方案可审阅后单独处理。没有实测的项目标记未验收。
- [ ] 独立审阅，修复实质问题，core→SDK→产品顺序合入并推送 main；不提交用户的 .gitignore 修改和 tests/spikes。

## 历史证据（首发格式归一前）

扩容阶段：core 12/12、BSP/port 12/12（含 ASAN）、产品工具 36/36、service/transport/UI 回归、SDK 45（1 个 Windows symlink 权限跳过）及 transport 25/package 7、手机 app 15/review 8 已通过对应测试。新增游戏/查询/删除功能需要追加验收，不能沿用这些结果宣称完成。

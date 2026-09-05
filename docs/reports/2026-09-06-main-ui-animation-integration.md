# main UI 与压缩动画集成验收记录

日期：2026-09-06。状态：代码整合、独立审查及上下位机代码验证完成；本文随普通 merge 提交，未进行实机操作。

## 范围与取舍

固件分支 `codex/integrate-main-dev-hybrid`，合并前 `5cec7746689cb6ec81bcd0ff8170edbc12e006ed`，
普通合并 main `f2dce4122837a525c0b93ac95444d2370748e1f5`。
用户最终决定完全采用 main UI/UX 与动画，并同步修改上位机。

- Home/Launcher、Wallpaper/GIF、Sheet、Menu Host、KEY、素材管理、充电/关机均按 main。
- 压缩素材使用 main EEGF v2，接收采用 EENV 与 main BLE 协议，唯一 `asset_store` 裸分区写入者。
- 保留 Weather、Pomodoro、Codex Usage 的业务，页面改为统一 Menu Host 局部 View；天气/用量仍使用演示数据。
- 保留 V1/S3 板型、触摸选择及 BSP 诊断；显示使用 main 80 MHz、32 行内部 SRAM 双缓冲。
- 旧 EEPA、SPIFFS Wallpaper、配对/rebind、独立 Launcher 源码和 fixtures 保留作历史，不进入当前固件运行时。

[548 项逐文件清单及全部 25 项冲突决策](../handover/2026-09-06-main-alignment-inventory.md)
记录合并前差异和最终处理；此前缺失的 104 个 main 文件已全部进入工作树。

## 必要修正

1. `gif_bank.c` 在读取目录前验证完整目录范围，逐帧校验 offset/length/scratch 上限，避免加法溢出；紧凑表采用 memcpy 读取，不改 main EEGF 格式。
2. 补启 main 关机页依赖的 Montserrat 28，四种 main 字号按原字体/脚本扩充新增词条。
3. wrapper 校验双 OTA 分区和四项实际 flash 输入（bootloader、分区表、otadata、ota_0），不沿用旧 factory/SPIFFS 布局。
4. 修正 profile 测试重复读取同一分区文件、Host asset picker 缺共享事件 include、DATA 特征文档遗漏 WRITE 属性。
5. 为无 PMIC 的 S3 profile 补齐 main 新增 IRQ API 的不支持实现；该任务初始化后按能力退出，不访问不存在的硬件。
6. 签名构建的 flasher 参数使用 `flash_size=keep`，wrapper 必须从受 manifest 保护的生成配置验证容量，保留该参数以免改写签名镜像头。

## 固件验证

| 验证 | 结果 |
| --- | --- |
| 当前 Suite all | 10 组通过，0 失败 |
| Main Host 回归 | 5 个真实 LVGL/服务可执行测试通过，含新增 3 个业务 View、语言/字形及原 main 生命周期断言 |
| 保留业务 | app_bridge 与 domain_models 两目标通过，原领域断言未改写 |
| EEGF C parser | 11 个目录/边界/非对齐场景 + 5 个真实共享 bank 通过 |
| 共享字节 | 15 文件哈希/长度一致；13 manifest 项、5 编码器 oracle、3 分层负例、2 EENV/2 asset/6 控制帧通过 |
| OTA wrapper | 2 profile × keep/显式参数 4 正例，18 错误配置拒绝；manifest 9 项产物受哈希保护 |
| V1 构建 | clean 起点后最终 wrapper exit 0；签名镜像 1,970,176 bytes / 2,097,152 槽，余 124 KiB |
| S3 构建 | clean 起点后最终 wrapper exit 0；签名镜像 1,904,640 bytes / 4,194,304 槽 |
| 实际编译闭包 | V1 98 / S3 97 组件，main runtime 存在，旧 SPIFFS/EEPA/Wallpaper worker/Launcher 未编入 |
| Git/审查 | 25 冲突均解决，独立审查问题已修复；构建/缓存/签名密钥/日志未纳入提交 |

构建从空目录开始，首次失败后修复所发现配置与链接问题并完成最终构建。
最终提交的构建清单由 `tools/build.ps1` 重新签发，位于忽略的 artifacts 目录；
镜像哈希以对应最终 HEAD 清单为准。日志留在本地 `esp32/.cache/main-*.log`。

`Suite all`（`main` 同义）现在选择当前产品回归；旧目录全选及旧架构断言保留为
`Suite legacy`，未删除旧断言。合并前 35/35 仅是历史基线。

共享样本位于 [main-eegf](../protocols/fixtures/main-eegf.README.md)：
静态/双帧 zlib、双帧 MJPEG、透明 GIF disposal、466×466 动画、EENV、asset、控制帧和分层负例。
独立验证覆盖固定文件 SHA/长度、RGB565 像素、目录/时长/对齐、main Python 编码器重建、
真实生产 C 解析器、EENV 拼接与 START target=1 / VERIFY CRC32 / ACK received。

## 上位机

指定任务 `01a0729d-4e1e-7650-a511-bddaff0e59ce` 在独立工作树
`C:/Users/landin/.codex/worktrees/main-eegf-app/EEBadge-APP`、分支 `codex/main-eegf-assets` 整改。
已完成提交 `07175895f125c62c1d81599887940d7c34597445`，工作树干净；
676 Flutter tests passed、6 可选截图 skipped，31 Android JVM tests passed，
Flutter analyze 无问题，real-local debug APK 构建及审计通过。主任务另核对其提交中
15 份 fixture 与固件完全相同，并读取最终 analyze/JVM/audit 日志、复算 APK SHA256。

APK：`build/app/outputs/flutter-apk/app-debug.apk`（相对于上述 APP 工作树），
205,889,032 bytes，SHA256 `4a34b46430bfb96c2462ac1aeb19a0b64a869a0e01e09cee5a2b32eb88f47d89`。
APP 上传静态/动画 zlib EEGF；MJPEG 仅 fixture。当前视频最多 12 帧，5/8/10 fps
对应 2.4/1.5/1.2 秒，本地包上限 6 MiB；没有将这些限制描述为固件能力协商。
原 APP main 与历史 raw-v2 工作树未改写，未推送或安装。
现行格式和连接合同见 [EEGF/EENV 交接](../handover/2026-09-06-main-compressed-animation-app-brief.md)。

## 合并提交完成时的实机范围

本轮未擦除、烧录、安装手机应用或进行 BLE 实传。新固件的显示、触控、上传、播放、
删除、重启恢复及物理生命周期仍待实机验收；先前已配对的设备仍运行旧版本。
构建使用本地开发签名密钥，密钥、构建目录、缓存、镜像及日志均不提交。
V1/S3 使用不同布局，后续设备迁移必须绑定准确 profile 和签名身份。

随后获得授权的实机验收、DLE 修正与 Pet 恢复结果见
[实机验收记录](2026-09-06-main-ble-hardware-acceptance.md)。以上测试和 APK 数字为
合并提交 `ccc6274` 时的记录，不替代后续记录中的版本与验证范围。

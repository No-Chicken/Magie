# Main Launcher 实机烧录验证

## 固件与设备

- 用户在应用迁入提交完成后明确要求烧录验证。
- 固件：`53f4ba6036a4e734fda754551eed72b8584e3597`，eebadge_v1，ESP-IDF v5.5.4。
- 烧录前重新构建，manifest 的提交和源码摘要已验证；App SHA256：`f47773c1507fbb1e5ee5d4e71d2c94c197dce2d1fc5fc307827a66a415522a8d`。
- COM4：ESP32-S3 rev0.2、16 MiB Flash、8 MiB PSRAM，设备 MAC `7c:4f:ad:bc:25:80`。

## 当前数据备份与隔离

确认 Pet 任务已释放串口后，重新读取当前完整 16 MiB。解析备份确认原应用为 `eebadge_pet / 840fdfd`，原分区表及 MD5 正确。备份 SHA256：

`5484c7c20e8e0e420ac581c20158082cda62ed0d43ad03d781779f3ddd196ed0`

烧录前对实机完整 16 MiB 做只读摘要比对，通过。所有 Pet 恢复文件仅从这份新快照切出，没有使用旧 8402867 或 026cd7f 备份。

沿用此前确认的临时隔离布局：factory `0x10000+0x200000`、临时 NVS `0x210000+0x4000`、临时 storage `0x220000+0x4f0000`。临时 NVS/storage 都位于原 Pet factory 区内；不修改仓库的量产分区表。

三段写入地址为 bootloader `0x0`、分区表 `0x8000`、填充后的临时 factory `0x10000+0x700000`。写入前校验本地镜像哈希和扇区擦除边界；三段写入均通过 esptool 哈希校验。没有整片擦除。

烧录后、启动前，再只读核对以下原保护区，全部与新备份 digest 一致：

| 原保护区 | 范围 |
| --- | --- |
| Pet NVS | `0x9000+0x6000` |
| phy | `0xf000+0x1000` |
| Pet save / content / recovery | `0x710000+0x8f0000` |

## 启动与验收范围

启动日志确认 `eebadge / 53f4ba6`，8 MiB PSRAM 测试通过；CO5300 首帧提交完成，触摸设备注册成功，LVGL task 启动，RTC、AXP2101、QMI8658A 初始化完成，`app_main` 返回。

临时 storage 为空，日志明确显示没有素材；Wallpaper 使用 main 占位显示。天气和 GPT/Codex 额度仍为演示 provider。本轮没有上传素材或验证 BLE / OTA。

物理验收请求用户执行：新菜单进入番茄钟、设置 00:05 并开始、观察阶段切换，额度刷新/翻页，天气显示，以及各应用 KEY 返回。用户反馈「全部都是跟原本的样式不一致」，要求查看并修复。**本轮 UI 实机验收失败；不能以驱动注册或桌面测试替代，也未获得上述业务交互全部通过的确认。** 当前正在对照原页面和 main 规范定位视觉迁入缺口。

收到反馈后已关闭本轮串口 monitor，COM4 释放。采集期间未发现 panic、assert、看门狗或 Brownout；这不改变 UI 验收失败的结论。

设备保留本次 main 临时验收固件，没有恢复 Pet。新备份、恢复文件、计划和日志均位于本工作树忽略目录 `esp32/.cache/launcher-53f4ba6-hardware/`，不提交镜像或串口日志。

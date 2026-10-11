# 固件 0.0.4 双缓冲直通验证

ESP32-S3 / eebadge_v1，466×466 圆屏，ESP-IDF v6.1、LVGL 9.5.0。本轮仅改宿主实现，固件从 0.0.3 递增为 0.0.4；core/SDK 保持 0.0.3，Guest ABI、包格式、BLE schema 不变。设备仍为 Bird `demo.sky-hop`（升级编号 4）、Wave `demo.wave-sim`（升级编号 7），均使用 AOT，无重新打包。

## 同固件对照

使用同一个 0.0.3 测试镜像切换直通/Canvas，随后生成 0.0.4 默认启用镜像。计量为 10 秒 `PANEL_PERF.completed_refreshes / window_us`，不是 Guest 发布率或光学撕裂测量。剔除启动、路径切换混合窗口和 Bird 结束游戏后的静止窗口。

| 场景 | 完成刷新率 |
| --- | --- |
| Bird，双缓冲直通，动态窗口 | 27.87–28.07 FPS |
| Bird，同固件 Canvas，动态窗口 | 19.88–20.38 FPS |
| Wave，20×20 / 130 粒子，直通连续倾斜 | 30.17 FPS |
| Wave，掀浪、平稳及主题，直通 | 30.27–30.37 FPS |

Bird 约提升 40%。新直通超过同固件 Canvas，故固件 0.0.4 对支持的独立原生帧默认开启。没有据此将 Wave 改回 40×40；本轮未复测大规模物理配置。

Bird 动态直通的绘制约 16.7–17.0 ms，其中 native core 约 7.2–8.0 ms、HUD 约 1.7 ms、压紧/字节换序约 7.2 ms；剩余传输等待约 3.8–4.5 ms。CPU 绘制与 DMA 重叠，`direct_transfer` 只记录没有被绘制覆盖的等待，不是完整总线传输时长。计时包含抢占，不能直接当作纯 CPU 占比。

原始忽略目录日志：`tmp/gfx-round3-bird-direct23-bench.log`、`gfx-round3-bird-canvas23-bench.log`、`gfx-round3-wave-direct23-bench.log`。旧串行压紧+换序约 32 ms；尝试逐对普通 memcpy 时达到约 53 ms，未采用。工程有 `-fno-builtin-memcpy`，且 Xtensa 会将 C 换序表达式识别成 `__bswapsi2` 调用。最终使用对齐的显式 builtin 读写和寄存器换序；反汇编热循环仅字读写、移位/掩码/合并，没有逐像素函数调用。常规 memcpy/字节换序回退仍保留用于不满足对齐的情况。

## 缓冲所有权和刷新边界

- 暂停实际 BSP display 的 LVGL refresh timer，等待 `display->flushing` 清零，再进入 adapter dummy 模式。限定 LVGL 9.5、PARTIAL、RGB565_SWAPPED、非 TE；依赖私有 buffer 字段的部分有编译版本检查。
- 借用 LVGL 原来的两块内部 SRAM DMA 缓冲，不再另申请直通像素条带。以两块中较小的真实容量和 LVGL stride 算行数，最多 32 行。466 像素在本机 stride 为 960 字节，一块为 30,720 字节。
- UI 交替绘制 A/B；发送任务等待独立 DMA 通知，完成信号使用静态 semaphore。只能一笔在途，绝不改写 DMA 正在读取的源缓冲。结束、错误回退和退出都先等待完成，再恢复 adapter 和 timer 的原暂停状态。
- 专用发送任务栈在 PSRAM，仍有任务控制对象等固定成本；“零新增像素条带”不表示整条路径零内存成本。保留 PSRAM Canvas 供回退，未宣称释放整张 Canvas。
- KEEP_PREVIOUS、旧绘制、页面切换、顶层弹窗和未知可见控件回退 Canvas。文字和返回按钮仍用真实 LVGL 字形/对象绘制，按状态变化强制完整恢复。

Bird 同固件实测直通活动临时条带 0，内部空闲 54,299 字节；Canvas 活动 CPU 条带 15,360 字节，内部空闲 39,127 字节。两次统计对象初始化略有差异，容量差的直接证据是实际条带占用，不把空闲差精确当作分配量。切换到 Wave 后申请/释放 2,639/2,639、活动条带 0。

## 圆屏与变化区域

变化区域同时裁剪 x/y，再向外对齐偶数列/行。圆屏按每条带最宽的圆内横向包络发送矩形，覆盖与圆相交的所有像素单元；没有逐行建立 466 个面板窗口。

32 行全帧为 182,476 像素 / 364,952 字节，相比 217,156 像素 / 434,312 字节减少 **15.97%**。理想逐行圆形约减少 21.46%，条带包络会多发送部分圆外像素。本轮没有宣称达到 21%。8 行可减少约 19.59%，却增加到 59 个窗口；未据此改小默认行数，避免增加窗口命令和调度成本。局部 Wave 帧还受 x/y dirty 范围进一步缩小。

## QSPI 时钟

工程原有 `BSP_LCD_QSPI_FREQ_HZ = 80 * 1000 * 1000`，面板 IO 的 `pclk_hz` 使用此值，启动日志也输出 80 MHz；本轮没有提高频率。IDF color transaction 使用 QIO。四线 80 MHz 的理想像素数据带宽为 40 MB/s，434,312 字节仅数据约 10.86 ms，当前圆形条带约 9.12 ms。

每条带还有 CASET/RASET、事务建立、完成通知和供给间隙。驱动 `tx_param` 会先等待前一颜色事务结束，单纯增加 queue depth 不能跨窗口流水。因此之前整帧约 23 ms 不能单独解释为时钟未到 80 MHz。此处核实的是软件配置和驱动路径，未使用逻辑分析仪测实际波形或确认面板超频上限。

官方 SPI 说明：[ESP-IDF SPI Master](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/spi_master.html)；S3 模组手册列出通用 SPI master 最高 80 MHz：[ESP32-S3-WROOM-2 数据手册](https://documentation.espressif.com/esp32-s3-wroom-2_datasheet_en.html)。SPI0/1 Flash 的频率不能用作该面板总线超频依据。

## 回归和设备交付

生产呈现器链接真实 LVGL：8/16/32 行借用、0/32/64 字节行对齐、延迟 DMA 源生命周期、绘制传输重叠、全部圆内像素/文字/返回按钮、横向 dirty、缓冲 guard、失败归还和非设备 Canvas 回退通过。BSP 测试从生产源提取完整 helper，覆盖 refresh timer 原暂停状态、末 DMA 等待、容量边界、adapter begin/end 和传输错误恢复。逐像素 154 项、提交 56 项及完整 UI 回归通过。桌面走 C 换序分支；Xtensa 分支另核对最终反汇编与公式，真机 FPS 不单独代表颜色验收。

仅写已确认设备 COM12 / MAC `7C:4F:AD:BC:25:78` 的 OTA1 应用槽 `0x310000`。最终固件 2,822,144 字节，SHA-256 `bbaa401b12712943be6d4d5088668d46d17acf6f372841a41635c1731c061ea7`，烧录校验成功。开发台架镜像开启既有测试台；发布 profile 默认关闭测试台。真实倾斜方向、可听音效和光学撕裂不以自动化替代验收。

最终 0.0.4 连续三轮 Bird 按键音效 → Home → BLE 接收成功广播。Home 时 direct active=0、活动临时条带为 0，codec hardware closed；内部空闲分别为 53,159、52,883、52,875 字节。BLE 初始化后基线会改变，不能把首次与后续比较为泄漏；三轮无 assert、panic、看门狗复位，日志 `tmp/gfx-round3-final24-cycles.log`。

BLE 查询确认固件 0.0.4、core/SDK 0.0.3、ESP-IDF v6.1、LVGL 9.5.0；应用目录仅上述两款，包摘要保持不变，隔离目录为空。没有增加诊断 Guest 或重新安装游戏。

结束时恢复正式 Wave，最终完整窗口 30.27 FPS，direct enabled/active 均为 1；临时条带 active/bytes 均为 0、内部空闲 60,903 字节。两款 `selected_backend=2`、`fallback_reason=0`，无运动/触摸/按键注入残留。最终日志 `tmp/gfx-round3-final24-wave.log`、`gfx-round3-final24-status.log`。

DMA 完成回调丢失仍可能阻塞等待，不能在超时后复用仍在传输的缓冲；若 adapter 退出连续失败，维持原有实验故障边界，不宣称已覆盖所有驱动恢复场景。

## 后续待办（本轮收尾，不阻塞 0.0.4）

以下为本轮结束时收到的复核意见；未重新逐项审计 SDK，待确认项不作为已证实缺陷。

| 项目 | 现状 / 后续方向 | 处理时机 |
| --- | --- | --- |
| KEEP_PREVIOUS 直通 | 当前明确回退 Canvas；以后为保留上一帧的局部绘制补直通支持，先确定持久画面、损坏区域和回退恢复契约 | 下一款静态界面多的应用需要时优先 |
| 打包与换序 | Bird 每帧约 7.2 ms；评估上传纹理/调色板时预换序、紧凑行直接渲染，需同时兼容字形、透明混合和 Canvas 回退，不能仅删除现有转换 | 下一款游戏需要时，实测决定 |
| FRAME_DONE | 尚未实现送屏完成事件；以后明确完成语义、订阅、队列合并和退出生命周期，再支持按完成节奏出帧 | 需要更精细帧节奏时 |
| SDK 头文件与注释 | 复核意见指出 tinyrt.h / tinyrt_gfx.h 重复 gfx 声明、guest-gfx-v1.h 引用不存在；核对后统一声明入口并修正引用 | 对第三方开放 SDK 前 |
| SDK 命令编码辅助 | 复核意见指出目前缺少编码辅助；核对现有接口后补 gfx_rect()/gfx_sprite() 等辅助和最小示例，覆盖字段范围、端序、容量与错误行为 | 对第三方开放 SDK 前 |
| 包图形能力协商 | 待确认：app.json 的 graphics 字段，以及老固件安装要求新固件的包时是否提前提示；需联合核对 manifest、打包校验、安装兼容检查和设备 UI | 后续协议 / SDK 审核，确认后再安排 |

本轮停止功能开发；后续优先处理 SDK 开放前的声明与编码易用性，再按实际应用需求推进显示优化。

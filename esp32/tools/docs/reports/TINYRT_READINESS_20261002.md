# TinyRT 0.1.0 候选版验收（2026-10-02）

> 历史验收记录：本文的 NES/SkyTrail 证据对应当时已退役的示例，不代表当前应用列表。当前开发示例为 [Flappy Bird](../../../tinyrt-sdk/examples/flappy/README.md) 和 Wave Simulator（`examples/wave_sim`）。旧应用安装在设备独立包库，删除源码或升级固件不会自动卸载。

基于 ce3b9a2，执行首次发布就绪方案。格式、ABI、BLE schema、store均为1，产品版本0.1.0。核心和SDK在各自feature分支；main合入、公开v0.1.0标签与Release仍等待人工游玩认可。

## 两条路径

- 用户：新格式空包库 → 真BLE安装 → AOT选中且兼容/安全参数一致 → 游戏启动、连续滚动、KEY1跳跃、触摸cancel保留实体键 → 退出 → 查询/删除 → 重装 → 重启后保留及启动，逐项板测通过。
- 开发者：独立SDK目录+干净venv → new game → Zig build → 默认bundled真实WAMR run → 默认bundled自建wamrc pack --aot --development-key → validate → BLE安装demo.bundle-game → 实机输入后像素CRC变化，通过。未使用核心仓库构建应用、内部发布脚本或发布私钥。
- 交付：本地tmp/main-readiness/delivery-0.1.0-final，含factory.bin、完整Windows SDK ZIP、两个trpkg、操作README与SHA256。SDK需要Python、wasm32 C编译器；wamrc需要微软v14 x64运行库>=14.51。公开附件尚未发布。

## 游戏与性能证据

原创MIT NES SkyTrail，由6502 ROM处理滚动、跑跳、金币、敌人和START。mapper0资源播放器，不含其他商业ROM；上下左右/A/B/START/SELECT与KEY1=A已接入。256×240源图通过Host最近邻缩放到338×317完整圆内，410×384大图可切换。

| 滚动窗口 | 产帧 | UI获取 | Host绘制 |
|---|---:|---:|---:|
| 10.044447秒 | 23.69 FPS | 23.60 FPS | p50上界14ms，p95上界15ms |
| 10.042508秒 | 23.70 FPS | 23.80 FPS | p50上界14ms，p95上界14ms |

上述不是光学面板FPS或触摸延迟，不是60FPS，也不代表任意NES游戏。第一次完整CPU压力ROM（忙等序列不同）约12.6FPS；不能把它与最终ROM当同一编译物的加速比。当前主要成本仍为Guest完整PPU/CPU路径，单64线回调约7–8ms、一帧约5次，Host缩放绘制约13ms。

仅对不可变NROM PRG中的无副作用JMP自循环进行三周期批处理；待处理中断/mapper hooks始终走原CPU。背景/精灵完整重画，无背景缓存。相同最终ROM、相同240帧输入，优化ON/OFF的CPU/PPU寄存器、RAM、VRAM、OAM、调色板、周期余量和像素摘要逐帧相同：trace SHA256 5d9f36740188be7c9cc8b3bb204017b33894686fca6e1d843af0a943d19fa27c。

## 验证范围与已纠正判据

- Core主机19项（首轮16通过，修复后失败项和签名fixture依赖4通过），SDK包21、BLE39、契约快照15；新增资源与缩放边界123301检查。
- 真WAMR runner18项、干净venv预览，包括draw-only应用不接未授权CLOCK，自动pointer/KEY按订阅过滤。
- UI真实LVGL套件、缩放像素、生产页面等待/配对/接收/错误/完成截图；OTA与应用共享布局，E61E #389BFF旋转，中间48px配对码。
- TypeScript协议26项及build；C wire900检查；factory19项及生成清单核验。
- NES原生19项，含滚动/跳跃/金币/巡逻/重置、非法/截断ROM；240帧等价对照。
- 未重复此前30分钟长稳和20轮BLE；本轮有限BLE因格式/输入变化进行了对应验收。

第一轮“松手背景不变”把跳跃角色也纳入CRC，已改为左侧纯背景ROI并实测通过。后续试验因期间重打包后沿用旧SHA删除标识得到status8，属于正确的精确身份拒绝；已用最终包完成独立安装验证。不能把这两次harness结束写成全套一次通过。

开机图库scratch内存两次内部RAM申请失败后回退PSRAM（现有日志），应用运行期间计数未增加。与应用回调失败区分，未把字符串子串tx_format_failures=0当成整体分配失败为0。

## 最终设备与人工门槛

已核实COM12设备MAC 7c:4f:ad:bc:25:78。有限试验都在finally中回写OTA0与包库/app_data备份并verify-flash；最后的试玩部署另行安装两个独立包，写入关闭测试控制台/性能采样的普通固件并核验摘要和启动。保留原assets与配对。原始整Flash备份仍在忽略目录。

当时的验收要求是在应用大厅选择旧横版示例，体验约10分钟并反馈卡顿/输入/退出；该要求仅属于历史记录，不再作为当前安装指引。没有人工意见或光学记录，不能声明已满足D3、main ready或低输入延迟。

当前代码审查发现的CLOCK权限、缺按键、CANCEL实体键以及SELECT遮挡返回键均已修复并复审关闭。后续：人工验收、必要性能改进、squash合main与标签/Release发布，再推进服务端固定编译签名、APK、音频/mapper与新芯片适配。

## 协作入口

- 主工程集成：`codex/app-hall`，815bf12；核心：`codex/round-ui-lifecycle`，6bf19d2；SDK：`codex/round-pomodoro`，909575a。三个feature分支已推送，子模块锁定对应实际提交。
- 安装/删除/查询人工流程：[APPS_TESTING.md](../APPS_TESTING.md)；干净工厂镜像边界：[TINYRT_DEVELOPER_RELEASE.md](../TINYRT_DEVELOPER_RELEASE.md)；二开指南：[SDK AGENTS.md](../../../tinyrt-sdk/AGENTS.md)；原创游戏：[Flappy Bird README](../../../tinyrt-sdk/examples/flappy/README.md)。
- UI改动入口：`components/ui/common/ui_transfer_layout.h`、`components/ui/pages/apps/ui_page_app_install.c`；OTA页面复用该布局。游戏玩法与ROM位于SDK，固件只保留运行/绘制/输入/包管理。

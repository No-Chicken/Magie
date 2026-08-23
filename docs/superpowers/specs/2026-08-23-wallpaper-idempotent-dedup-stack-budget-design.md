# Wallpaper 幂等提交、启动去重与栈预算设计

日期：2026-08-23

## 背景与根因

APP 上传的是一个完整 EEPA 动画包。固件仓库也始终以“一包一个条目”保存媒体；图库使用动画首帧作为封面，预览播放器逐帧解码并在末帧后回到第 0 帧。因此，多张相同动画卡片不是一包被拆成多帧，而是同一包在重试中被多次提交。

设备先前在启动时重启，是因为 Wallpaper IO 任务的 12,288 B 栈被启动校验路径耗尽。将仓库 SHA 校验块从 4,096 B 降为 512 B 后，启动路径恢复稳定，但最终生产 ELF 证明 COMMIT 路径仍存在独立栈峰值：

- `worker_task`：3,056 B；其中包含被内联的两个 1,304 B 迁移缓冲。
- `commit_verified_staging`：1,520 B。
- `publish_manifest`：3,968 B。
- `wallpaper_manifest_decode`：2,656 B。
- 协议、存储、NVS 和 ABI 调用还会继续消耗栈。

这条路径可能在 manifest 已持久化、COMMITTED 状态尚未送达时破坏内存。APP 重试后便会留下另一个独立条目。静态自定义壁纸使用同一提交路径，同样受影响。

## 目标

1. 相同内容的静态壁纸或动画包只对应一个仓库条目。
2. 历史重复条目在启动时自动、原子地合并。
3. COMMIT 重传成为幂等操作，并返回原有 item ID。
4. 保留最早的 item ID，同时采用最近一次上传的标题和媒体信息。
5. 去掉 `worker_task` 的固定迁移缓冲栈占用，为 COMMIT 和启动路径留下确定余量。
6. 保持图库首帧封面、预览动画循环播放和现有协议格式不变。

## 非目标

- 不修改 APP 上传格式、EEPA 包格式或 GATT 协议。
- 不把动画拆成多个仓库条目。
- 不通过缩短动画或降低帧数规避固件栈峰值。
- 不擦除整个 Wallpaper 分区或 NVS。
- 不自动合并仅标题相同但内容不同的条目。

## 内容身份与合并规则

仓库使用以下条件识别可自动合并的内容：

- SHA256 完全相同；且
- `byte_length` 完全相同。

相同 SHA256 但长度不同被视为异常元数据，不自动合并，也不删除任何 blob。媒体种类和动画参数不参与身份判定，因为它们由同一份已验证内容导出；合并后采用时间上最新条目的媒体信息。

每个重复组执行以下规则：

- 保留 item ID 最小的条目及其 blob，维持稳定身份。
- 使用 item ID 最大的条目的标题、subtitle 和媒体信息作为最终元数据。
- 保留条目的 `blob_key`、digest、byte length 和 item ID 不变。
- 删除其余重复条目对应的 blob，但只能在新 manifest 已持久化并读回校验成功之后执行。

## 启动时原子去重

`wallpaper_repository_open` 完成 manifest 选择、blob 校验和条目恢复后，构造规范化 manifest：

1. 按现有条目顺序扫描并建立重复组。
2. 为每组保留最早 item ID，并合入最新元数据。
3. 如果没有变化，不写 manifest，也不删除 blob。
4. 如果有变化，递增 manifest generation，将规范化 manifest 写入备用槽。
5. 读回备用槽并完整解码、逐字段校验。
6. 提交 KV 成功后切换 active slot，并更新内存仓库状态。
7. 最后通过既有 namespace cleanup 删除已不再被 manifest 引用的重复 blob。

如果步骤 4–6 任一环节失败，旧 manifest 继续有效，所有重复 blob 保留。若步骤 7 失败，规范化 manifest 仍有效，未删除的 blob 作为无引用对象留待下次启动继续清理。

## 未来 COMMIT 的幂等行为

上传内容完成长度、SHA256 和媒体校验后，仓库在采用 staging blob 前检查现有 manifest：

1. 如果不存在相同 SHA256 和长度的条目，沿用现有新建条目流程。
2. 如果存在匹配条目，保留最早 item ID，并用本次上传的标题和媒体信息生成 proposed manifest。
3. 元数据发生变化时，先原子发布 proposed manifest；没有变化时不重复写 manifest。
4. manifest 成功或无需更新后，删除 staging blob、释放 reservation，并返回既有 item ID。
5. 上层照常发送 COMMITTED，状态中的 item ID 是保留条目的 ID。

发布元数据失败时不得删除 staging，也不得改变现有条目；提交返回失败，既有传输清理逻辑负责回收 staging 和 reservation。

## 栈预算修复

两个 `WALLPAPER_MANIFEST_SERIALIZED_BYTES` 迁移缓冲从 `migrate_legacy_wallpaper_nvs` 的自动对象移入单例 `wallpaper_io_worker_t` 工作区。Worker 是唯一所有者，迁移只在 Worker 启动阶段使用，因此无需新增锁或动态分配。

该改动增加约 2,608 B 静态 BSS，但会从 `worker_task` 的固定栈帧中移除同等规模的自动对象。与直接增加任务栈相比，它不会让所有 Worker 生命周期永久保留更大的 FreeRTOS 栈，也不会依赖编译器是否内联辅助函数。

最终生产构建必须用真实 ESP32-S3 ELF 反汇编确认：

- `worker_task` 栈帧不再包含两个迁移缓冲；
- 最深 COMMIT 路径在 12,288 B 配额内保留明确余量；
- 启动仓库校验路径仍在预算内。

若真实 ELF 仍未留下足够余量，不通过提高任务栈掩盖问题，而是继续将 manifest publish/codec 临时工作区移出任务栈。

## 播放与界面行为

动画显示路径不修改：

- 图库卡片仍显示 EEPA 首帧封面。
- 进入预览后仍启动一个播放器实例。
- 播放器仍按 frame index 递增，并在末帧后回到第 0 帧。
- 去重后每个内容身份只显示一张卡片。

启动去重可能使总卡片数下降。保留最早 item ID 可避免同一内容的稳定身份发生变化；若 UI 此前指向已删除的重复 item ID，则现有 catalog 归一化逻辑选择有效条目，不保留悬空引用。

## 故障处理

- 同 SHA、不同长度：保留全部条目并记录异常，不自动删除。
- manifest 写入、读回、解码或 KV commit 失败：保留旧 manifest 与所有 blob。
- cleanup 删除失败：保留已提交的新 manifest，标记 cleanup pending，下次启动重试。
- staging 删除失败：幂等提交不报告成功，避免 COMMITTED 与存储状态不一致。
- 现有 blob 校验失败：沿用仓库 fail-closed 可用性语义，不借去重路径恢复或替换损坏内容。

## 测试与验收

按 TDD 顺序增加以下回归：

1. 历史 manifest 含多个相同静态条目时，启动后只保留最早 ID，并采用最新标题。
2. 历史 manifest 含多个相同动画条目时，启动后只保留一个条目，并保留最新媒体信息。
3. manifest 发布失败时，不删除任何重复 blob，不改变旧 manifest。
4. manifest 成功、cleanup 失败时，新 manifest 有效，孤立 blob 留待下次清理。
5. 重传相同静态内容返回原 item ID，repository count 不增加。
6. 重传相同动画包返回原 item ID，并更新标题和媒体信息。
7. 同 SHA、不同长度不自动合并。
8. 迁移工作区不再是 `worker_task` 调用链上的自动大对象。
9. 生产 ELF 栈帧检查、完整 Host/Architecture/Workflow 套件及生产构建通过。
10. 不擦除存储烧录 COM4；启动后重复卡片自动合并，动画预览持续循环，串口观察无 panic、assert 或复位。

## 交付约束

- 保持当前分支，不切换、合并、rebase 或推送。
- 只提交本设计、实施计划和本功能相关文件。
- 保留工作区内既有未提交修改，不纳入本功能提交。
- 不执行整分区擦除；自动删除仅限新 manifest 已持久化后确认无引用的重复 blob。

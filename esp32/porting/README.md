# 固件迁移来源

`source-lock.json` 固定两类只读来源：

- `eepakiFirmware`：已在 ESP32-S3-Touch-AMOLED-1.75C 实机验证的 BSP、显示和触控实现。
- `simulator`：历史审查过的 466×466 Launcher、Weather、Pomodoro、Wallpaper 和
  Codex Usage 行为、动画与资源。

`source-map.json` 只描述来源职责和目标 EEBadge 分层。`adapt-required` 文件必须
按目标组件 API 重构，不能原样跨层复制；`unchanged` 文件才允许由导入工具写入。

导入器只通过 Git 对象数据库读取锁定提交，不读取来源工作树文件，也不覆盖已存在
目标。团队机器可通过 `EEBADGE_EEPAKI_SOURCE_ROOT` 和
`EEBADGE_SIMULATOR_SOURCE_ROOT` 指定本地只读仓库：

```powershell
.\tools\import-source.ps1 -VerifyOnly
```

任何来源升级都必须先更新锁文件和映射、通过来源完整性测试，再单独评审；不得把
`simulator/` 作为 CMake include path 或 ESP-IDF component 直接链接。

2026-09-06：独立 Launcher UI 已退役。source-lock/source-map 保留来源记录；导入器继续校验来源字节与整套哈希，但跳过所有 components/ui/ 目标，不恢复已删除的旧 UI，也不覆盖 main UI。当前 UI 以 Home/MenuHost 和 strings.csv 字体生成流程维护。

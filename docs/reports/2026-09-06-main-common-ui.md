# 子 App 统一 main 字体与公共入口

基于已合并的 main `e8e8f72`，在 `codex/restore-main-font-system` 修复。用户要求恢复 main 字体，并统一公共实现、避免另开接口。本次不再次合入或推送 main。

## 修改

- 番茄钟、GPT 额度、天气全部使用 main 现有 CAPTION 18 / BODY 24 / TITLE 36 / MENU_TITLE 48 角色；英文 Montserrat，中文/日文等线。此前子 App 使用过独立 Noto 字体，本次删除六份资源及其加载器、API、专用生成/打包工具。
- 文本与按钮复用 `ui_label`、`ui_button`、`ui_apply_font`、`ui_i18n_tag`、`ui_retranslate`。动态图文在公共语言刷新之后重绘；滚轮两部分使用 BODY 字体和行距。未新增公共 UI 或字体接口。
- 保留各 App 的环形计时、额度环、纸艺天气和业务；图形重置/分页控件继续用 LVGL 原生控件。主框架、MenuHost、上滑返回、Wallpaper、BSP、服务与配置所有权未改。
- 四份 CJK 普通 4bpp 字库仍来自 Deng.ttf、固定 lv_font_conv 1.5.3。main 框架文字在四个角色全部保留，新增 App 字符按实际角色加入 `font_roles.json`，避免无用大字重复占满 v1 槽。保持 `LV_USE_FONT_COMPRESSED=0` 和 main 双 draw unit。
- 原 16/18、20、28/38、58 字号分别归入 18、24、36、48 角色。日文取消按钮加宽以容纳统一 BODY 字号；Codex 计划分隔符改为 main 英文字库支持的 ASCII `/`。

## 验证

- 真实 LVGL 字体归属测试先在原实现报 `Non-main typography: Pomodoro`，迁移后通过。
- `tests/run-tests.ps1 -Suite all`：10/10、0 失败。按钮加宽后再次运行 main-ui：5 个真实 LVGL 测试可执行文件通过；覆盖语言切换、业务动作、触摸及资源生命周期。
- 字体 CTest 1/1：当前字形与完整参考一致；合并前 main `f2dce41` 原有 4 × 252 个字形的度量及 681372 个 A8 像素保留。累计参考比较 2162 次字形、1444821 个相同像素；双线程各 2000 次解码，0 解码失败、0 坏像素。
- 检查英文/中文/日文番茄钟主界面与编辑器、额度页和天气截图；日文取消文本已恢复单行。独立只读审查未发现阻断项，角色清单所需字符缺失数为 0。
- 顺序构建 v1 / s3 成功，签名 app 分别 2035712 / 1970176 字节，槽容量分别 2097152 / 4194304 字节。v1 首次被 Windows GBK 日志编码异常中断，切换 UTF-8 后成功；s3 保留现有 CST816S Kconfig/未使用 BSP 函数警告。
- `git diff --check` 通过；构建目录、缓存、镜像、串口日志均不纳入提交。

## 实机

- 2026-09-06 烧录代码提交 `647337623f154c2176e033f2dea15d74b21f20aa`。烧录前验证当前提交、源码摘要、构建清单、镜像摘要、设备 MAC、当前 60f6274 版本、临时分区表与既有完整备份。
- 只写 `0x10000` 的 2035712 字节 app，esptool 校验通过。SHA256：`482ff1f1621e033f07217a67b4fbae39eca4912629571d171ad97d40f0d6bc94`。设备仍为已确认的 eebadge_v1 临时 factory/Pet 保护布局；没有写 bootloader、分区表或擦除设置/内容。
- 启动版本为 6473376；显示、触摸初始化成功，原三份素材可读取。约 115 秒运行日志无 error、panic、assert 或 watchdog 记录；保留既有显示初始化、I2C、手势识别及 GIF scratch 使用 PSRAM 警告，不据此声称所有异常场景已覆盖。
- 用户实机验收 Launcher、番茄钟、GPT 额度、天气、滚轮和上滑返回后明确回复：**「显示和操作均没问题」**。
- 串口监测正常退出，COM4 已释放。原始日志与烧录计划仅存本地忽略目录 `.cache/main-common-ui-hardware/`。本修复未再次合入/推送 main。

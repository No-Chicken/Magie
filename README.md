# Magie 魔法吧唧

466×466 圆屏电子吧唧：图片与 GIF 展示、快捷设置、独立游戏安装，以及 BLE / USB 固件升级。目标板是 ESP32-S31 V2，设备只执行与固件兼容的 AOT 应用。

## 仓库结构

| 路径 | 职责 |
|---|---|
| [esp32](esp32/README.md) | 固件：板级驱动、产品服务、LVGL 界面、素材、OTA 与 TinyRT 集成 |
| [esp32/tinyrt](https://github.com/No-Chicken/tinyrt) | 子模块：应用包、原子包库、应用生命周期、WAMR、ABI / 协议契约 |
| [esp32/tinyrt-sdk](https://github.com/No-Chicken/tinyrt-sdk) | 子模块：应用模板、编译、预览、打包、BLE 客户端及示例应用 |
| [docs](docs/) | 跨仓的素材测试夹具、数据手册、设计源文件 |

版本以文件为准：固件 `esp32/VERSION`、运行时 `esp32/tinyrt/VERSION`、SDK `esp32/tinyrt-sdk/VERSION`，示例应用版本见各自 `app.json`。

```powershell
git clone --branch main --recurse-submodules https://github.com/No-Chicken/Magie.git
cd Magie
# 已有克隆更新远程地址和依赖：
git remote set-url origin https://github.com/No-Chicken/Magie.git
git submodule sync --recursive
git submodule update --init --recursive
python esp32/tinyrt/scripts/fetch_wamr.py
```

两个子仓用 submodule 固定提交，SDK 的 `contracts/source.json` 固定核心契约来源。跨仓变更先验证并推送 core / SDK，再更新本仓的子模块指针。

## 从哪里开始

| 想做什么 | 入口 |
|---|---|
| 构建固件、烧录、OTA、传素材、装应用 | [esp32/tools/README.md](esp32/tools/README.md) |
| 了解固件架构与开发约定 | [esp32/README.md](esp32/README.md) |
| 设备怎么操作 | [esp32/docs/user-guide.md](esp32/docs/user-guide.md) |
| 写一个 TinyRT 应用 | [esp32/tinyrt-sdk/README.md](esp32/tinyrt-sdk/README.md) |
| 应用大厅、安装与交付 | [esp32/tools/docs/APPS_TESTING.md](esp32/tools/docs/APPS_TESTING.md) |

## 关键边界

- **AOT 与芯片绑定**：S31 使用 RISC-V，安装时校验目标和 AOT 世代；安装后用 `selected_backend=2`、`fallback_reason=0` 核对后端。桌面预览使用解释器，其耗时不代表设备帧率。
- **固件与应用的校验不同**：固件 OTA 用工程私钥签名，设备验签；应用包不校验来源，设备只检查包结构、完整性、ABI、权限和 AOT 兼容性，安装由 BLE 配对和屏幕确认把关。
- **普通 OTA 不改分区表**：只写备用应用槽。跨布局迁移需要备份与数据搬移；`factory.bin` 是会覆盖整机数据的初始化镜像。布局见 [esp32/README.md](esp32/README.md#flash-分区)。
- **不提交的东西**：签名私钥、设备备份、配对 PIN、构建缓存。AI 方案在对话中确认，过程计划与验证报告不在工作区留存；现有忽略规则防止误提交。

## 命名与兼容性

产品、固件工程和开发工具使用 `Magie` / `magie` / `MAGIE`；通用运行时与 SDK 保留 `tinyrt` 和 `tinyrt-sdk`。系统设置使用 `magie` NVS 命名空间，切换后采用默认设置。

以下名称属于既有协议或数据格式，保留以兼容现有设备、网站、工具及素材：

| 标识 | 用途 |
|---|---|
| `EEOT` | USB 固件、素材和应用传输帧 |
| `EEDB` | 开发固件 USB 调试帧与 `eedb.py` 工具 |
| `EENV` | BLE/USB 素材传输信封，携带素材名称和类型 |
| `EEAS` | Flash 素材目录 |
| `EEGF` | 图片与动画 bank |

源码中的旧产品名只保留在仿真器安装器的旧入口清理/指南迁移规则、旧开发构建缓存的回归夹具，以及 `docs/protocols/fixtures/main-eegf.provenance.json` 的历史素材来源记录中。SDK 固定摘要的 `wamrc.exe` 另含一条原构建环境的诊断路径；保留该二进制以维持编译器摘要及 AOT 兼容性。历史版本记录和 Git 历史保持原文。

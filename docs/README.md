# Magie 固件开发入口

设备操作和产品介绍见[项目首页](../README.md)。编译 ESP32 固件需要主仓库、两个子模块和 WAMR 源码。只写轻应用可以直接从 [TinyRT SDK](https://github.com/No-Chicken/tinyrt-sdk) 开始。

## 仓库结构

| 路径 | 职责 |
|---|---|
| [esp32](../esp32/README.md) | 固件：板级驱动、产品服务、LVGL 界面、素材、OTA 与 TinyRT 集成 |
| [esp32/tinyrt](https://github.com/No-Chicken/tinyrt) | 子模块：应用包、原子包库、应用生命周期、WAMR、ABI / 协议契约 |
| [esp32/tinyrt-sdk](https://github.com/No-Chicken/tinyrt-sdk) | 子模块：应用模板、编译、预览、打包、BLE 客户端及示例应用 |
| [docs](./) | 跨仓的素材测试夹具、数据手册、设计源文件 |

版本以文件为准：固件 `esp32/VERSION`、运行时 `esp32/tinyrt/VERSION`、SDK `esp32/tinyrt-sdk/VERSION`，示例应用版本见各自 `app.json`。

## 准备固件源码

首次克隆时一并取出主仓库指定的 TinyRT 和 SDK 提交。

```powershell
git clone --recurse-submodules https://github.com/No-Chicken/Magie.git
cd Magie
```

已有本地仓库时，在仓库根目录同步子模块即可。

```powershell
git submodule sync --recursive
git submodule update --init --recursive
```

WAMR 单独下载。以下命令在仓库根目录运行，脚本按 [TinyRT 依赖锁](../esp32/tinyrt/dependencies.lock.json) 获取源码，只适用于目标目录还不存在的情况。

```powershell
if (-not (Test-Path esp32/tinyrt/third_party/wamr)) {
    python esp32/tinyrt/scripts/fetch_wamr.py
}
```

若已有 WAMR 源码，确认工作区干净且提交与锁文件中的 `wamr.revision` 一致。使用其他路径时，在配置固件的命令中传入 `-DWAMR_SOURCE_DIR=<源码绝对路径>`。CMake 会准备并验证运行时补丁。接着按[构建与烧录](../esp32/README.md#构建与烧录)准备签名密钥和构建目录。

SDK 的 `contracts/source.json` 固定核心契约来源。跨仓变更先验证并推送 core / SDK，再更新本仓的子模块指针。

## 从哪里开始

| 想做什么 | 入口 |
|---|---|
| 构建固件、烧录、OTA、传素材、装应用 | [esp32/tools/README.md](../esp32/tools/README.md) |
| 了解固件架构与开发约定 | [esp32/README.md](../esp32/README.md) |
| 设备怎么操作 | [esp32/docs/user-guide.md](../esp32/docs/user-guide.md) |
| 写一个 TinyRT 应用 | [esp32/tinyrt-sdk/README.md](../esp32/tinyrt-sdk/README.md) |
| 应用大厅、安装与交付 | [esp32/tools/docs/APPS_TESTING.md](../esp32/tools/docs/APPS_TESTING.md) |

## 关键边界

- **AOT 与芯片绑定**：S31 使用 RISC-V，安装时校验目标和 AOT 版本；安装后用 `selected_backend=2`、`fallback_reason=0` 核对后端。桌面预览使用解释器，其耗时不代表设备帧率。
- **固件与应用的校验不同**：固件 OTA 用工程私钥签名，设备验签；设备检查应用包的结构、完整性、ABI、权限和 AOT 兼容性，不验证应用来源。BLE 需要已绑定的客户端，USB 无需配对。接收入口和确认步骤见[应用安装说明](../esp32/tools/docs/APPS_TESTING.md)。
- **普通 OTA 不改分区表**：更新备用固件槽和启动选择。跨布局迁移需要备份与数据搬移；`factory.bin` 是会覆盖整机数据的初始化镜像。布局见 [esp32/README.md](../esp32/README.md#flash-分区)。
- **不提交的东西**：签名私钥、设备备份、配对 PIN、构建缓存。AI 方案在对话中确认，过程计划与验证报告不在工作区留存；现有忽略规则防止误提交。

## 命名与兼容性

产品、固件工程和开发工具使用 `Magie` / `magie` / `MAGIE`；通用运行时与 SDK 保留 `tinyrt` 和 `tinyrt-sdk`。系统设置使用 `magie` NVS 命名空间，未保存的设置使用默认值。

以下名称属于既有协议或数据格式，保留以兼容现有设备、网站、工具及素材：

| 标识 | 用途 |
|---|---|
| `EEOT` | USB 固件、素材、应用传输和外设输入帧 |
| `EEDB` | 开发固件 USB 调试帧与 `eedb.py` 工具 |
| `EENV` | BLE/USB 素材传输信封，携带素材名称和类型 |
| `EEAS` | Flash 素材目录 |
| `EEGF` | 图片与动画 bank |

安装器、测试和素材来源记录统一使用当前命名。SDK 的 Windows 编译器使用稳定的相对源码诊断路径，并在 provenance 中记录处理前后的文件摘要；既有 AOT 兼容标识与协议格式保持不变。Git 历史保留原文。

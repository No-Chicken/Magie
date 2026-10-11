# EEBadge

466×466 圆屏电子吧唧：图片与 GIF 展示、快捷设置、独立游戏安装，以及 BLE / USB 固件升级。支持 ESP32-S3 V1 和 ESP32-S31 V2，两块板共用产品界面与服务，通过板级配置选择驱动、引脚和芯片目标。

## 仓库结构

| 路径 | 职责 |
|---|---|
| [esp32](esp32/README.md) | 固件：板级驱动、产品服务、LVGL 界面、素材、OTA 与 TinyRT 集成 |
| [esp32/tinyrt](https://github.com/No-Chicken/tinyrt) | 子模块：签名包、原子包库、应用生命周期、WAMR、ABI / 协议契约 |
| [esp32/tinyrt-sdk](https://github.com/No-Chicken/tinyrt-sdk) | 子模块：应用模板、编译、预览、打包、BLE 客户端及示例应用 |
| [app](app/README.md) | 微信小程序通信原型 |
| [docs](docs/) | 跨仓的协议规格（素材包格式与测试夹具）、数据手册、设计源文件 |

版本以文件为准：固件 `esp32/VERSION`、运行时 `esp32/tinyrt/VERSION`、SDK `esp32/tinyrt-sdk/VERSION`，示例应用版本见各自 `app.json`。

```powershell
git clone --branch main --recurse-submodules https://github.com/No-Chicken/EEBadge.git
cd EEBadge
# 已有克隆更新依赖：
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
| 应用大厅、安装与交付 | [esp32/tools/docs/APPS_TESTING.md](esp32/tools/docs/APPS_TESTING.md)、[TINYRT_DEVELOPER_RELEASE.md](esp32/tools/docs/TINYRT_DEVELOPER_RELEASE.md) |

## 关键边界

- **AOT 与芯片绑定**：S3 为 Xtensa、S31 为 RISC-V，应用包按目标分别打包，不能混用；安装后用 `selected_backend=2`、`fallback_reason=0` 核对后端。桌面预览使用解释器，其耗时不代表设备帧率。
- **两种签名相互独立**：固件 OTA 用工程私钥签名；应用包用发布者密钥签名。公开开发钥只用于 `demo.` 开发包，量产需配置受控发布钥。
- **普通 OTA 不改分区表**：只写备用应用槽。S3 与 S31 的分区布局不同，跨布局迁移需要备份与数据搬移；`factory.bin` 是会覆盖整机数据的初始化镜像。布局见 [esp32/README.md](esp32/README.md#flash-分区)。
- **不提交的东西**：签名私钥、设备备份、配对 PIN、工具链、构建缓存，以及 AI 生成的计划与验证报告（`docs/superpowers/` 等已忽略）。

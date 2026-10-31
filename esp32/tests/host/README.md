# 固件主机测试

统一编译真实产品 `.c`，通过同名假依赖替代平台接口；测试不访问设备。

## 运行

在 `esp32/` 下执行：

```powershell
cmd /c tests\host\run.cmd
```

入口自动定位 MSVC，生成 UI 翻译表后配置、构建并执行全部 CTest；
输出在 `build/host-tests/`。需初始化 `tinyrt`、`tinyrt-sdk` 子模块，
并准备 `managed_components/lvgl__lvgl`（可先执行一次固件构建）。
Python 工具仍使用 `python -X utf8 -m unittest discover -s tools/tests -p "test_*.py"`。
`HOST_TEST_PYTHON` 可指定含 Pillow/NumPy 的 Python；默认使用 IDF Python 环境。
TinyRT port 的 ROM CRC 使用 IDF 6.1 源码，可用 `IDF_PATH` 指定位置。

已有构建可单独复跑目标：

```powershell
ctest --test-dir build/host-tests --output-on-failure -R service_session_review
```

EEGF 字节一致性样本使用固定压缩流；采用 zlib-ng 的环境可能在像素一致时
仍因压缩字节不同失败。

## 目录

| 目录 | 内容 |
|---|---|
| `ui/` | 真实 LVGL 界面、像素与字体回归，截图预览脚本 |
| `svc/` | 设置、升级、素材、电源、应用会话与协议 |
| `ble/` | 管理命令、停止、配对与传输生命周期 |
| `bsp/` | direct buffer 与音频初始化清理 |
| `acc_proto/` | pogo 外设协议：测试向量、COBS 边界、坏帧、随机字节流、双方状态机与断联场景 |
| `eedb/` | EEDB 调试桥帧：测试向量、日志混流与重叠魔数、坏 CRC、超长长度、命令长度表 |
| `tinyrt_port/` | 真实 port、应用分区和存储规则 |
| `eegf/` | 真实 bank 解码及 APP/FW 字节一致性 |
| `fakes/include/`、`fakes/src/` | 共用平台头与可控同名依赖实现 |

## 界面回归

`ui_tests` 链接真实 LVGL、页面管理器、`ui.c`、Home / Panel、菜单、应用页、充电与关机页和字体，服务层用替身，用 pointer 与事件入口驱动。截图输出到 `build/ui_tests/*.bmp`；`EEBADGE_UI_TEST=<filter>` 只跑一组。`ui_font_coverage` 检查四语词条与图标的实际字形。

`ui_tests`、`asset_picker_tests` 的源文件显式依赖生成的 `common/lv_i18n.h`：插入词条会改变枚举编号，这条依赖保证翻译表与使用方同批重编。

`ui/render_transfer_previews.ps1` 把测试截图拼成 `build/host-tests/transfer_preview.png`，画面状态来自测试桩，不是设备实传照片。

不覆盖：BLE 栈与 Flash 实际写入、真实并发时序、触摸抖动、硬件刷新性能、ESP 堆与断电恢复。截图是 466×466 方形 framebuffer，圆形可视边界需上板确认。主机通过不等于板上 BLE、时序或帧率已验证。

## 添加测试

1. 在所属目录加入测试源，显式列出需要链接的产品 `.c` 与假依赖。
2. 注册 `add_test()`；保留原目标的警告级别及错误选项。
3. 内部接缝放组件私有头，公开头保持产品接口；不增加产品测试条件分支。
4. 不读、截取或改写产品源文本，不 `#include` 产品 `.c`。
5. 共享平台头只放一份；依赖替身通过外部同名函数链接，按需提供重置、
   失败注入与调用记录。特定协议的生成配置夹具可放在目标目录。

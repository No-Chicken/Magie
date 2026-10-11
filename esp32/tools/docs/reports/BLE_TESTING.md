# BLE 升级与接收页测试

> 历史记录：`ble_update.py`、`ble_transfer_test.py`、`test_ble_workflow.py` 已于 2026-10-11 从 tools/ 移除，需要复现可从 Git 历史取回。日常升级用 `tools/cli/ota.py`。

## 日常一命令升级

先在设备打开“升级与传图”（也可点快捷栏蓝牙）。在工程根目录执行：

```powershell
python tools/ble_update.py
```

入口使用当前 Python（本机 `C:/Python314/python.exe`，需已安装 bleak），调用绝对路径 `build_utf8.bat build`，成功后才推送签名 `build/eebadge.bin`。不运行 flash、erase-flash、素材 ERASE，也不更换签名私钥。设备地址省略时只允许扫描到唯一目标。

```powershell
python tools/ble_update.py --scan
python tools/ble_update.py --skip-build --address AA:BB:CC:DD:EE:FF
```

将示例地址替换为只读扫描确认的实际地址。升级写入非运行 OTA 槽，并在校验成功后更新启动选择；不改素材分区。失败不会自动重试。普通串口 app 更新不必然擦素材，但整片擦除、重建分区或重写素材会破坏已有数据。

首次从旧接收页安装新版时，重启行为由**旧固件**决定：旧页没有自动重启功能，推送完成后需手动重启。新版运行后再进行本轮倒计时/锁手势验收。

## 本地回归（不写设备）

### 2026-10-03 吞吐回归

WinRT 刚连接时可暂报 MTU 23，约 250 ms 后才更新为 517。发送端现在最多等待 3 秒，按数据特征的 `max_write_without_response_size` 选择分片；旧设备超时保留 20 字节回退。OTA、素材发送和受控 BLE 板测共用此逻辑。

设备将 2M PHY 请求延后至已认证 START 的 sink 初始化成功后，避免连接初期与其他链路协商发生 `0x2a`（Different Transaction Collision）。连接间隔、DLE 所有权和 host 栈保持原配置。

同机、同文件、相同 256 KiB 已确认窗口的对照结果：原固件 20 字节分片为 13.09 KiB/s，原固件 480 字节为 15.67 KiB/s，延后 PHY 请求后 480 字节为 43.32 KiB/s；三组均零块重传。完整签名 OTA 实测 2,756,608 字节、63.1 秒、42.6 KiB/s、零块重传，设备确认 MTU 517、2M PHY 和 RSA 验签成功。该速度是本机本次结果，不是所有适配器的最低保证。

分片协商、超时及断连的本地回归：

```powershell
python -X utf8 -m unittest discover -s tools/tests -p test_ble_chunk.py
```

### 其他接收流程回归

```powershell
cmd /c tools\ui_tests\run.cmd
python -X utf8 -m unittest discover -s tools -p test_ble_workflow.py
```

UI 测试使用真实 LVGL 和模拟服务快照；PC 测试检查构建失败不推旧包、只读扫描、显式地址、块边界中止且无 FINISH、业务拒绝与取消超时。通过不等于板上 BLE/Flash/显示已验证。

## 准备 demopic1（仅本地编码）

本机编码环境和 BLE 环境不同，PIL 在 Espressif Python 中：

```powershell
& C:/Espressif/tools/python/v6.0.2/venv/Scripts/python.exe -X utf8 tools/internal/bank_from_file.py assets/demopic1.png build/demopic1.bank
```

## 单用例板测

以下每条命令都会实际操作指定设备；不要批量无人值守运行。每次先触摸打开接收页，每轮记录屏幕结果和串口日志。建议先装新版，然后图传失败/取消/成功，最后固件失败/取消/成功。固件失败/取消也会改写非运行槽的部分内容，故成功升级放在最后。

```powershell
# 图传失败：仅修改内存信封副本，预期红色失败，不产生有效目录项
python tools/ble_transfer_test.py --address AA:BB:CC:DD:EE:FF --target asset --file build/demopic1.bank --case failure
# 设备取消：在下一个已确认块边界暂停，你点击暗红取消；应回 Menu
python tools/ble_transfer_test.py --address AA:BB:CC:DD:EE:FF --target asset --file build/demopic1.bank --case cancel
# 发送端 ABORT（不提交）；也可将 case 改为 disconnect 验证发送端断连
python tools/ble_transfer_test.py --address AA:BB:CC:DD:EE:FF --target asset --file build/demopic1.bank --case abort
# 图传成功：追加一项 demopic1_test，5 秒返回 Home
python tools/ble_transfer_test.py --address AA:BB:CC:DD:EE:FF --target asset --file build/demopic1.bank --case success
# 固件失败：只在内存截断镜像，预期校验拒绝且不切启动槽
python tools/ble_transfer_test.py --address AA:BB:CC:DD:EE:FF --target firmware --file build/eebadge.bin --case failure
python tools/ble_transfer_test.py --address AA:BB:CC:DD:EE:FF --target firmware --file build/eebadge.bin --case cancel
# 固件成功：5 秒重启，确认版本和 demopic1_test 仍存在
python tools/ble_transfer_test.py --address AA:BB:CC:DD:EE:FF --target firmware --file build/eebadge.bin --case success
```

默认每个 32 KiB 块后延时 0.5 秒；`--delay 1` 可放慢，取消默认在至少 30% 的块边界暂停，`--at-percent` 可调整，`--timeout 30` 是等待触摸取消的时限。到期没断连会判失败，不冒充取消成功。搜索没有倒计时；5 秒仅用于 SUCCESS 后的按钮动作。

注意：素材同名重传是**追加**而不是覆盖，手动按钮/自动倒计时各测一次会新增两项；本脚本不自动删除、清空或回滚。失败/取消可能留下未提交字节，但不应新增有效目录项。现有服务语义是固件中止回等待、素材中止记失败；主动中止和业务校验失败要分开看。

每轮验收：禁止下拉；取消返回 Menu 后恢复下拉；失败红色且无新有效资源；100% 尚在校验时仍是取消；确认 SUCCESS 后才绿色进度、蓝色按钮；点击立即动作、不点 5 秒动作；重新进入没有旧倒计时；重启后素材仍可显示。协议 ACK 只能证明服务响应，不能证明屏幕和持久化，后者必须人工观察/日志确认。

执行代理需遵守硬件写入保护：只有用户预先在代理运行环境设置 `CODEX_ALLOW_HARDWARE_WRITE=1` 才能代执行写设备命令；代理不得自行设置。未开启时用户可自行运行上述明确目标的命令。

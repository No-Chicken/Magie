# MVP 人工压力测试

> 历史记录：`ble_update.py`、`ble_transfer_test.py`、`test_ble_workflow.py` 已于 2026-10-11 从 tools/ 移除，需要复现可从 Git 历史取回。日常升级用 `tools/cli/ota.py`。

从 `esp32` 目录执行。先升级本次修复后的 `build/eebadge.bin`：旧固件的简化大厅没有普通卡片点击启动回调。固件 OTA 支持 BLE / USB；图片、GIF 与子应用目前只支持 BLE。接收页等待连接 120 秒超时，再经过 5 秒返回；传输命令自身的响应超时是独立参数。

## 准备与基线

使用普通交互式 PowerShell。先确认设备地址和端口，关闭占用同一 USB 端口的串口监视器。每个用例单独执行，重新进入相应接收页；不要一次粘贴全部命令。

```powershell
Set-Location C:\projects\Git_Projects\EEBadge\esp32
$BleAddress = '7C:4F:AD:BC:25:7A' # 用本轮扫描结果核对 / 替换
$UsbPython = 'C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe'
$UsbPort = 'COM12'               # 用下面端口列表核对 / 替换
$AppPackage = 'tinyrt-sdk/examples/flappy/release/demo.sky-hop-v0.0.1-wasm-aot/package.trpkg'
& $UsbPython -X utf8 -m serial.tools.list_ports -v
# 设备：Settings → 传输通道 → BLE；进入“升级与传图”
python -X utf8 tools/internal/ota_push.py --transport ble --scan
python -X utf8 tools/internal/ota_push.py --transport ble --address $BleAddress --info --pair
```

首次连接输入设备显示的六位码。已绑定后可省略 `--pair`。当前环境 BLE 脚本用 `python`（C:/Python314/python.exe，含 bleak）；USB 脚本用 `$UsbPython`（ESP-IDF Python，含 pyserial）。素材编码也使用 ESP-IDF Python（含 Pillow / NumPy）。这两个解释器目前的依赖不同，不要混用。

测试前记录已有图片 / GIF / 应用数量和应用最高分，拍下版本信息。设备进应用大厅后保持大厅打开，再查目录与容量：

```powershell
python -X utf8 tools/internal/tinyrt_push.py list --address $BleAddress
python -X utf8 tools/internal/tinyrt_push.py storage --address $BleAddress
python -X utf8 tools/internal/tinyrt_push.py info --app-id demo.sky-hop --address $BleAddress
```

未安装 demo.sky-hop 时最后一条报告不存在属于正常结果。先验证原有内容，再做装卸测试。卸载应用会删除其存档；素材删除也会实际删除所选项。

## 固件 OTA：BLE 与 USB 各测 5 轮

设备 Settings 选择与命令相同的通道，再进入“升级与传图”。先用成功 OTA 升级本次修复，然后做中断用例，最后再成功升级一次。

```powershell
# BLE 成功 OTA；未配对时追加 --pair
python -X utf8 tools/internal/ota_push.py build/eebadge.bin --transport ble --address $BleAddress
# USB 成功 OTA；设备先改为 USB 通道，并保持接收页
& $UsbPython -X utf8 tools/internal/ota_push.py build/eebadge.bin --transport usb --port $UsbPort
# 重启后重新进入 USB 接收页，查询 build 摘要确认运行的是目标固件
& $UsbPython -X utf8 tools/internal/ota_push.py --transport usb --port $UsbPort --info
```

每个通道分别测试：成功；传输约 10/50/90% 时 Ctrl+C；传输中点击设备“取消”；中途断链。BLE 断链可关闭电脑蓝牙；USB 断链拔数据线，设备需由电池继续供电，否则同时变成掉电测试。中断后先退出 / 重新进入接收页，检查旧固件仍能运行，原图片与应用仍在，再重传完整镜像。USB Ctrl+C 会尝试发送 CANCEL，断链时可能等待响应超时；以设备状态与后续重传为验收依据。

BLE 有可定位中断百分比和校验失败的专用脚本（已配对，保持 BLE 接收页）：

```powershell
# 校验失败：内存中截断镜像，不改原文件；不应切换运行槽
python -X utf8 tools/ble_transfer_test.py --target firmware --file build/eebadge.bin --address $BleAddress --case failure --delay 0
# 30% 时暂停；终端提示后在 30 秒内点设备“取消”
python -X utf8 tools/ble_transfer_test.py --target firmware --file build/eebadge.bin --address $BleAddress --case cancel --at-percent 30 --delay 0
# 主动 ABORT / 主动断连：每条重新进入接收页
python -X utf8 tools/ble_transfer_test.py --target firmware --file build/eebadge.bin --address $BleAddress --case abort --at-percent 50 --delay 0
python -X utf8 tools/ble_transfer_test.py --target firmware --file build/eebadge.bin --address $BleAddress --case disconnect --at-percent 90 --delay 0
```

`--delay` 是每块延时；2.6 MiB 固件用 `--delay 1` 会非常慢，压力测试推荐 0。专用脚本目前只有 BLE 版本，USB 通过普通发送命令配合手动取消 / Ctrl+C / 拔线测试。

## 图片 / GIF：装载与卸载 20 轮

设备先选 BLE 并进入“升级与传图”。编码只在电脑生成文件，不写设备。

```powershell
& C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe -X utf8 tools/internal/bank_from_file.py assets/demopic1.png build/stress-image.bank
python -X utf8 tools/internal/assets_push.py build/stress-image.bank --name stress-image --kind image --address $BleAddress
```

成功后观察绿色结果和“返回(5s)”，返回 Home，左右滑动找到图片。双击 SW1 进入素材删除模式，顶部勾选本轮图片，底部“删除”；未选择时删除按钮应不可点。另测勾选后取消，图片应保留。删完重新进入 Home，检查其他图片未误删。每 5 轮正常重启，确认删除和保留结果持久化。

GIF 用自己的 GIF 文件路径编码，命令如下；接收成功后长按展示屏切到 GIF 页查看和删除。

```powershell
& C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe -X utf8 tools/internal/bank_from_file.py 'C:\path\test.gif' build/stress-gif.bank
python -X utf8 tools/internal/assets_push.py build/stress-gif.bank --name stress-gif --kind anim --address $BleAddress
```

同名发送会追加，不能用同名重复传输代替卸载；每轮先删本轮新增项。不要使用 `--erase`，它清空整个素材库。素材最多 16 项，达到上限 / 空间不足应明确失败并保留旧素材。

图片传输中断与失败：每条重新进入 BLE 接收页；把 `--at-percent` 分别换为 10、50、90 各测一轮。

```powershell
python -X utf8 tools/ble_transfer_test.py --target asset --file build/stress-image.bank --name stress-interrupt --address $BleAddress --case cancel --at-percent 50 --delay 0
python -X utf8 tools/ble_transfer_test.py --target asset --file build/stress-image.bank --address $BleAddress --case abort --at-percent 50 --delay 0
python -X utf8 tools/ble_transfer_test.py --target asset --file build/stress-image.bank --address $BleAddress --case disconnect --at-percent 50 --delay 0
python -X utf8 tools/ble_transfer_test.py --target asset --file build/stress-image.bank --address $BleAddress --case failure --delay 0
```

中断 / 校验失败不应增加可用素材项，既有图片应正常显示；再次完整传输应能成功。

## 应用：安装、运行、卸载 20 轮

设备进入应用大厅，滑到中央“＋添加应用”，点击进入接收页。安装按提示在设备确认，脚本终态必须为 `installed` 或 `already-installed`，100% 字节进度不代表安装成功。

```powershell
python -X utf8 tools/internal/apps_push.py $AppPackage --address $BleAddress
```

回大厅后点中央 Flappy Bird 卡片：应启动游戏；触摸或 SW1 短按起跳，SW1 长按退出。左右拖动卡片不应误启动，连点不应启动多个实例。完整启动 / 退出先重复 20 次；每 5 次正常退出并重启，确认最高分保留。

保持应用大厅打开，查询并卸载：

```powershell
python -X utf8 tools/internal/tinyrt_push.py list --address $BleAddress
python -X utf8 tools/internal/tinyrt_push.py info --app-id demo.sky-hop --address $BleAddress
python -X utf8 tools/internal/tinyrt_push.py storage --address $BleAddress
# 在设备警告弹窗里点“取消”：目录和存档应不变；脚本拒绝属于预期
python -X utf8 tools/internal/tinyrt_push.py uninstall --app-id demo.sky-hop --address $BleAddress
# 再发同一条，在设备点“删除”：应输出 uninstalled
python -X utf8 tools/internal/tinyrt_push.py uninstall --app-id demo.sky-hop --address $BleAddress
python -X utf8 tools/internal/tinyrt_push.py list --address $BleAddress
```

设备确认需及时操作（手机管理确认约 20 秒，与 OTA 搜索 120 秒不同）。删除后大厅刷新，应无此卡片；重启后仍无此应用。重新点“＋”并安装，存档从新状态开始。大厅点击中央卡片启动，长按中央卡片进入共用删除确认弹窗；也可使用上面的 BLE 卸载命令。

应用中断测试务必先卸载测试包，否则同一个包会直接返回 `already-installed`，不能测到传输中断。重新安装，在 `PROGRESS` 约 10/50/90% 时 Ctrl+C 或点设备“取消”，断开后重新进大厅查 `list`，不应出现半包卡片。再完整安装并运行。断连用例可关电脑蓝牙，安装器可能自动重连重传；需检查最终输出，不能把一次断连等同于整个安装已终止。已有同 ID 更新的保留旧版测试需要真实的更高版本签名包，不能改包头或改文件名代替。

## 验收与记录

每轮记录：通道、操作、百分比、终端结果、屏幕结果、是否重启、原有内容是否保留。出现卡死 / 自动重启 / 误删 / 半包 / 重传失败立即停下，保留终端输出与屏幕照片，注明复现步骤。未观察到完整硬件结果的用例标为未验证。

| 项目 | 通过条件 |
|---|---|
| 等待超时 | BLE / USB 119 秒仍搜索，120 秒超时，5 秒后返回；连接后不继续搜索倒计时 |
| 成功 OTA | 校验完成，重启新 build，原素材 / 应用保留 |
| 中断 OTA | 不启动半镜像；退出接收页后可重新完整升级 |
| 素材装卸 | 目标项出现 / 消失，其他项保留，重启结果一致 |
| 应用装卸 | 目录、卡片和可执行包一致；卸载清掉该应用存档 |
| 运行压力 | 滑动不误触，短按可运行，多轮退出返回正常，无崩溃或明显持续退化 |

第一轮先完成以上无掉电用例。若做掉电测试，只在数据接收中切断设备供电，记下实际进度；重新启动后核对目录与旧内容再重传。不要把正常传完后的旧启动槽 / 回滚行为与半包接收中断混为同一个用例，也不要先跑清空 Flash / 修改分区命令。

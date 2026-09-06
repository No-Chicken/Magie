# EEBadge 固件工具

所有 ESP-IDF、Python、编译工具、缓存、构建产物和 manifest 都保存在 `esp32/`
内部。脚本不修改用户或系统 PATH，也不调用全局 `idf.py`。

```powershell
.\tools\bootstrap.ps1
.\tools\doctor.ps1 -Port COM3
.\tools\import-source.ps1 -VerifyOnly
.\tools\build.ps1 -Board eebadge_v1 -Clean
.\tools\flash.ps1 -Board eebadge_v1 -Port COM3
.\tools\monitor.ps1 -Board eebadge_v1 -Port COM3
.\tools\debug.ps1 -Board eebadge_v1 -StartGdb
```

For the frozen animated-wallpaper package and v2 trace fixtures, see
[`tools/wallpaper-animation/README.md`](wallpaper-animation/README.md). The
offline dry-run uploader neither builds firmware nor touches Bluetooth.

`build.ps1`、`flash.ps1`、`monitor.ps1` 和 `debug.ps1` 都用受限值
`eebadge_v1|eebadge_s3` 选择同一组 profile 产物；默认是 V1。设备工具只消费
`artifacts/build-manifest-v1.json` 或 `build-manifest-s3.json` 中经过大小和
SHA-256 绑定的七项产物。源码、提交或产物变化后必须显式重新构建。
设备脚本不会隐式构建，也不会调用 `idf.py flash`。

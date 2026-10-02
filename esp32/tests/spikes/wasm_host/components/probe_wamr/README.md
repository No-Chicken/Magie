# WAMR ESP-IDF 6.1 编译适配

仅适用于当前 spike 锁定的 WAMR 2.4.5（commit
`25bd7eb63e828e4bd242cc9b38d260b4b31c6605`）和 ESP-IDF 6.1 默认 picolibc。

上游 `espidf_file.c` 与 `espidf_platform.c` 使用 `struct stat` 和相关
POSIX API，却没有直接包含 `<sys/stat.h>`。IDF 6.1 的头文件组合不再
间接提供这些声明，因此出现未定义类型和隐式函数声明错误。此外，本机
picolibc 的 `<stdio.h>` 没有 `renameat` 声明；WAMR 平台源码自身已实现
同签名、返回 `ENOSYS` 的 stub。

本组件只对这两个源文件预包含 `idf61_posix_compat.h`，补齐系统头和该
stub 的声明。未修改上游源码、未排除平台源文件，也未新增警告屏蔽。
公共执行选项中的 WASI 关闭设置及工程的 MEMPROT 设置保持原样。

此适配只解决编译契约，不代表 `renameat` 或其他返回 `ENOSYS` 的平台
文件 API 已具备运行时支持；本实验没有向 guest 开放 WASI 文件系统。
编译通过不能代替设备上的解释执行、trap 与资源回收验证。

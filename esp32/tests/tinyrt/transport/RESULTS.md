# TinyRT 传输主机验证

2026-09-30，本记录只证明主机协议代码与编译结果，不证明真实 BLE 或手机流程。

| 检查 | 结果 |
|---|---|
| C 分片与授权策略 | 100 checks，通过；MSVC /W4 /WX |
| 现有 BLE stop 安全回归 | CTest 通过；停止 host 后才清理传输与管理上下文 |
| Python 客户端 | 9 tests，通过 |
| TypeScript 客户端 | 9 tests，通过 |
| 既有 PC BLE 工作流 | 8 tests，通过；构建失败用临时 wrapper fixture，不依赖 ignored 本地文件 |
| 微信本地构建 | TypeScript strict 编译通过；未发布 |

关键场景：默认 MTU23、最大消息、越界和乱序拒绝、断连清重组、请求编号、CRC-32/ISO-HDLC golden、target2、认证与唯一 owner 门禁、传输期间管理 BUSY、最终通知丢失后的持久查询、重连重发未提交事务、业务拒绝不重传。Python 和 TypeScript 的实际 Link 对象也参与测试，蓝牙 API 由边界替身提供。

TDD 证据：合法 HELLO 在空实现中失败后实现；未认证门禁测试失败后实现；PC 初始 6 tests 与手机初始 5 tests 全失败后实现；管理超时、真实 CRC/目标和 QUERY_NOT_FOUND 后继续 PREPARE 均观察到失败，再修正通过。最终增加跨目标 BUSY 和超时后拒绝复用旧连接回归并通过。

迁移后 C 构建入口为 `esp32/tests/tinyrt/transport/CMakeLists.txt`，建议使用新的 `build/tinyrt-transport` 构建目录。Python 客户端/配对测试已归独立 SDK 的 `tests/transport`，在 SDK 根执行 `python -X utf8 -B -m unittest discover -s tests/transport`；产品 app 使用 `npm --prefix app test` 和 `npm --prefix app run build`。上述表格保留历史验证日期，不表示本次重新验证硬件。

没有进行设备扫描、连接、配对、烧录、包安装或发布。Windows custom pairing API 已按本机 WinRT 方法检查，真正配对仍需板上验证；现有 Bleak 的 pair() 只有 Just Works，工具要求带认证的 PROVIDE_PIN 并拒绝降级。

已将真实签名 `demo.counter` v1（1164 bytes，公开测试 key_id=1）嵌入小程序，逐字节核验与 integration fixture 相同；TypeScript strict 重新编译通过。

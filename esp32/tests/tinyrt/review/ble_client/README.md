# BLE 与客户端独立审查及修复

日期：2026-10-01。范围：ble_ota、tinyrt/protocol、tinyrt_push.py、
app/src/protocol.ts、wx-radio.ts、pages/index/index.ts。原任务提到的
app/src/core 不存在，按实际源文件路径审查。无设备连接或硬件操作。

## 已确认并修复的 P2

1. management 分片发送在 timeout/close 后仍会继续：首帧延迟成功可导致旧会话
   发送剩余 7 帧；真实 wx radio 使用同一 deviceId，重连后会受到旧异步发送干扰。
   DATA 在主动 close 后也能继续发送。现在每次 await 前后校验连接与操作 generation，
   timeout/close 令其失效；DATA 写失败也关闭该 Link。
2. 切换设备保留上一设备 installed/progress 状态，即使新设备 LIST=0 仍显示已装操作。
   现在选择开始即清除 selected/installed/progress，验证 LIST 长度和数量，
   仅在新设备精确 info72 匹配时恢复 installed 操作。
3. 卸载将“不等于预期身份的成功 QUERY”当作成功。现在只接受 RemoteError(8)
   （NOT_FOUND）确认卸载，任何成功 QUERY 都报告未完成/确认异常；失败保留旧状态。

生产修改仅 app/src/protocol.ts 与 app/src/pages/index/index.ts，外加本地忽略的
miniprogram 构建产物。未修改被审 C/Python 文件。

## 红绿证据

独立夹具 review.test.mjs 直接读取、转译并执行生产 TS 源码；wx/radio 为主机模拟。
初始 3 项均 RED；扩展到 7 项后 6 fail / 1 pass；修复后 7/7 GREEN。
覆盖超时残留分片、DATA 关闭、切换到空设备、连接失败、精确已安装身份、
错误 QUERY、不存在确认。历史 red/green 原始日志保存在发布源码外的本地归档，
当前结果可按下方命令复现。

原有 app/tests/protocol.test.ts：9/9 GREEN。
tsc -p app/tsconfig.json（strict=true）：退出码 0。
copy-static.mjs：退出码 0；本地 miniprogram 已更新。

复现（仓库根目录）：

```powershell
node --test esp32/tests/tinyrt/review/ble_client/review.test.mjs
node --test app/tests/protocol.test.ts
node app/node_modules/typescript/bin/tsc -p app/tsconfig.json
```

## 关键链路审查结论

未发现其它确凿 blocking 问题；以下是源码证据，不是新的板上攻击测试：

- CTRL、DATA、MGMT 均经 authenticated()；要求加密、MITM、持久绑定、
  精确 owner 身份和 16 字节密钥。NimBLE 配置 SC only / security level 4；
  绑定数/连接数均为 1，存储错误 fail closed，禁止自动 eviction 和重复配对。
- MTU23 管理帧检查 magic/version/方向/id/总长/顺序/边界，错误清空解析器；
  最终重复 tail 不会再次 dispatch，断连/host reset 清空管理接收器。
- 活跃传输允许的管理命令仅 HELLO/LIST/QUERY。START 先 abort 当前 sink；
  不合法 target 不调用新 sink。target2 的 BEGIN 必须存在连接内 PREPARE
  且总长一致；开始后 PREPARE 被消费，断连 epoch 作废 queued work/prepare。
- VERIFY 只有长度及 CRC 都正确才调用 sink.write；失败 CRC/长度回零当前缓冲，
  committed watermark 不前移。PC/TS 丢失 ACK 均退出连接，下一连接查询持久身份，
  不在同一连接盲重发成功块。target2 最终仍由真实签名/整包 hash/身份校验约束。
- PC 和 TS 安装成功均要求精确持久 QUERY(info72)，不会仅凭 FINISH ACK 报成功。

BLE 客户端及适配层仍需要根代理统筹真机/手机验证。本夹具不声称模拟空口、
操作系统 BLE 栈或者完整 NimBLE。

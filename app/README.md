# 吧唧应用安装入口

本地微信小程序原型，使用与 PC 工具相同的 TinyRT v1 协议。用户首次在吧唧开放绑定、输入设备显示的六位数字后，可选择设备并点击安装。只有设备持久目录返回相同应用 ID、版本和整包 SHA-256 后，页面才显示安装成功。

`src/example.ts` 嵌入的 `demo.counter` 是通信原型夹具，不是当前应用列表。联调新包时用下方脚本替换。仓库没有放入账号或发布凭据，`touristappid` 仅用于本地导入；微信开发者工具、真实 AppID 和 Android 手机在手机验收阶段接入。

## 本地构建

在 `app/` 执行：

```powershell
npm ci --ignore-scripts
npm test
python -X utf8 tools/bundle_package.py <应用包.trpkg>
npm run build
```

用微信开发者工具导入此目录。TypeScript 源码在 `src/`，构建产物在忽略的 `miniprogram/`；修改代码后重新构建。打包脚本只嵌入提供的应用包及其整包摘要。`example.ts` 未配置包时，安装按钮禁用。

## 连接与恢复

- 所有分片默认不超过 20 字节，MTU 23 可用。管理消息上限 256 字节，有版本和请求编号。
- 连接时按 HELLO 能力选择分页目录，读取最多 16 个应用；未声明分页的宿主使用最多两个应用的列表。翻页遇到目录变化最多完整读取三次，错误游标、数量、身份、顺序或版本立即失败；64 位目录标记按字节保存，避免 JavaScript 数字精度损失。
- 安装前检查设备 HELLO 的实际容量。Flash 容量不改变应用运行内存和指令预算。
- 一个连接一次处理一个请求。超时关闭连接；重新连接后先查询完整身份，再决定是否从头重试。
- 最终 FINISH 通知丢失时，若持久 QUERY 已存在完整目标版本，显示成功；未知结果不能显示成功。
- 未提交传输最多重发一次；业务拒绝不自动重复写包。
- 绑定限制哪部手机可以请求安装、卸载和运行；设备校验包结构，不校验来源。

小程序使用系统配对，不明文发送共享令牌。腾讯官方类型文档说明 `makeBluetoothPair` 仅 Android，通常应让系统接管 PIN 配对；`setBLEMTU` 仅 Android，因此基础流程不依赖大 MTU。[官方 API 定义](https://github.com/wechat-miniprogram/api-typings/blob/master/types/wx/lib.wx.api.d.ts)

## 验证边界

TypeScript 测试覆盖分片、请求关联、超时、包目标与 CRC、未安装查询后继续准备、通知丢失重连、未提交重传、业务拒绝和同版本重复安装，以及多页目录、目录变化、畸形回复和设备包上限。真实 BLE、OS 配对、屏幕交互和 Android 手机兼容性不由这些主机测试代替。

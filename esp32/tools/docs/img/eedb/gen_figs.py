"""生成 tools/docs/EEDB.md 的配图。用法: python gen_figs.py [输出目录]，默认输出到本目录。

画布工具复用 components/acc_proto/img/gen_figs.py，两份文档风格一致。
"""
import importlib.util
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = sys.argv[1] if len(sys.argv) > 1 else str(HERE)
_spec = importlib.util.spec_from_file_location(
    "acc_figs", HERE.parents[3] / "components/acc_proto/img/gen_figs.py")
acc = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(acc)
acc.OUT = OUT
Canvas, C, F, F_S, F_XS, F_H, INK, GRAY_INK, RED, font = (
    acc.Canvas, acc.C, acc.F, acc.F_S, acc.F_XS, acc.F_H, acc.INK, acc.GRAY_INK, acc.RED, acc.font)


def fig_architecture():
    c = Canvas(2600, 1700, "图1  EEDB 调试桥总体结构")
    # PC
    c.box(80, 160, 620, 1380, (245, 245, 245), None)
    c.text((390, 210), "电脑", F_H)
    c.box(130, 280, 520, 170, C["yellow"], "AI 代理 / 测试脚本\n（Claude、Codex、CI）", F_S)
    c.box(130, 520, 520, 210, C["orange"], "tools/cli/eedb.py\n命令行 · --json 输出\n截图转 PNG", F_S)
    c.box(130, 800, 520, 170, C["white"], "tools/internal/eedb_proto.py\n帧编解码 · seq 匹配 · 重试", F_XS)
    c.box(130, 1040, 520, 170, C["white"], "日志：帧以外的字节\n原样显示（logcat）", F_XS)
    c.arrow((390, 450), (390, 516))
    c.arrow((390, 730), (390, 796))
    # USB
    c.arrow((700, 885), (930, 885), both=True)
    c.text((815, 830), "USB 线", F_XS)
    c.text((815, 940), "COMx\nUSB Serial/JTAG", F_XS)
    # firmware frame
    c.box(930, 160, 1590, 1380, (245, 245, 245), None)
    c.text((1725, 210), "吧唧固件", F_H)
    c.box(980, 760, 440, 250, C["blue"], "usb_link\n唯一读 USB 的任务\n按魔数分流", F_S)
    c.box(1500, 300, 960, 150, C["green"], "\"EEOT\" → svc_ota_wire\n固件 / 应用 / 素材传输（现有，不变）", F_S)
    c.box(1500, 560, 960, 220, C["purple"], "\"EEDB\" → svc_eedb\n白名单命令 · 定长校验 · 限速 · 自动松开\n仅开发构建编译（CONFIG_EEBADGE_EEDB）",
          F_S, dashed=True, outline=RED)
    c.arrow((1420, 820), (1496, 380))
    c.arrow((1420, 860), (1496, 670))
    targets = [
        (870, C["yellow"], "ui：虚拟触摸 indev · 截屏 · 控件树（经 app_bridge 请求）"),
        (1010, C["gray"], "bsp_button：KEY1 / 电源键注入"),
        (1150, C["green"], "svc_apps：启动 / 退出 / 卸载 · 手柄 · 姿态"),
        (1290, C["white"], "只读状态：版本、电量、当前页面、外设统计"),
    ]
    for y, color, label in targets:
        c.box(1640, y, 820, 110, color, label, F_XS)
        c.poly_arrow([(1560, 780), (1560, y + 55), (1636, y + 55)], width=4, head=18)
    c.text((1230, 1100), "ESP_LOG 文本日志\n照常从同一个口输出", F_XS, GRAY_INK)
    c.save("fig1-architecture.png")


def fig_frame():
    c = Canvas(2600, 1100, "图2  EEDB 帧格式（与 EEOT 同构，只换魔数）")
    c.fields(100, 220, 150, [
        (330, "blue", "\"EEDB\"", "4 字节"),
        (220, "gray", "ver=1", "u8"),
        (260, "purple", "type", "u8"),
        (330, "orange", "seq", "u32"),
        (330, "orange", "length", "u32"),
        (520, "yellow", "payload", "length 字节"),
        (330, "pink", "crc32", "u32"),
    ])
    c.text((1300, 500), "小端 · CRC32 覆盖 ver..payload · 响应 type|0x80，seq 原样带回 · 帧外字节是普通日志", F_S)
    c.box(100, 600, 1150, 400, C["white"], None)
    c.text((675, 650), "请求 payload：二进制定长", F_H)
    c.text((140, 820), "op 码决定长度，长度不对直接拒绝\n设备端不解析 JSON、不解析字符串路径\n最大 256 字节", F_S, anchor="lm", align="left")
    c.box(1350, 600, 1150, 400, C["white"], None)
    c.text((1925, 650), "响应 payload", F_H)
    c.text((1390, 820), "status:u16 + 数据\n结构化结果：设备生成的 UTF-8 JSON（只写不读）\n截图分块：二进制，最大 4096 字节", F_S, anchor="lm", align="left")
    c.save("fig2-frame.png")


def fig_commands():
    c = Canvas(2600, 1500, "图3  命令分组（白名单，没有列出的一律不存在）")
    groups = [
        ("gray", "设备 0x0_", "HELLO 版本与能力位\nSTATUS 页面 · 运行应用 · 电量\nREBOOT"),
        ("yellow", "输入 0x1_ / 0x2_", "TOUCH 按下 / 移动 / 抬起\nTAP · SWIPE · LONG（设备端生成时间线）\nKEY KEY1 / 电源 · GAMEPAD · MOTION"),
        ("blue", "屏幕 0x3_", "CAPTURE 抓一帧（全尺寸或 1/2）\nREAD 按偏移拉取分块\nRELEASE 提前释放缓冲"),
        ("green", "界面 0x4_", "UI_TREE 可点击控件：类型 · 文字 · 坐标\nUI_PAGE 当前页面名"),
        ("orange", "应用 0x5_", "LIST · LAUNCH · STOP · REMOVE\n安装：tap 大厅「添加」+ 现有 EEOT 传包\n（签名与验签一个不少）"),
        ("purple", "日志", "ESP_LOG 照常从同一个口输出\n帧外字节由 eedb.py logcat 显示\n不占命令通道"),
    ]
    x0, y0, w, h, gx, gy = 120, 180, 1120, 340, 120, 60
    for i, (color, title, body) in enumerate(groups):
        x = x0 + (i % 2) * (w + gx)
        y = y0 + (i // 2) * (h + gy)
        c.box(x, y, w, h, C[color], None)
        c.text((x + w / 2, y + 60), title, F_H)
        c.text((x + w / 2, y + 200), body, F_S)
    c.box(120, 1420 - 60, 2360, 90, C["lightred"], "不存在的能力：读写内存 · shell · 读写 NVS / 设置 · 配对密钥 · 擦写 Flash · OTA 旁路 · 关闭验签",
          F_S, dashed=True, outline=RED)
    c.save("fig3-commands.png")


def fig_input():
    c = Canvas(2600, 1500, "图4  输入注入路径：和真实输入走同一条链")
    c.box(100, 600, 420, 260, C["purple"], "svc_eedb\n校验 · 限速\n手势时间线", F_S)
    rows = [
        (180, "TOUCH / TAP / SWIPE", "app_bridge 注入队列（16 点）", "ui：虚拟 pointer indev\n与物理触摸并列", "LVGL 手势识别 → 宿主页面\n或经 ui_page_apps 转给子应用"),
        (520, "KEY", "bsp_button_inject()", "BSP 去抖与手势判定", "APP_EVT_BUTTON_* 事件\n认领 KEY1 的子应用"),
        (860, "GAMEPAD", "svc_apps_gamepad()", "手柄队列（与 pogo 同一条）", "子应用 kind 8"),
        (1200, "MOTION", "svc_apps 姿态覆盖", "替代 IMU 快照，off 恢复", "子应用 kind 7"),
    ]
    for y, name, step1, step2, dest in rows:
        c.text((720, y - 10), name, F_S)
        c.box(620, y + 30, 520, 150, C["white"], step1, F_XS)
        c.box(1220, y + 30, 560, 150, C["yellow"], step2, F_XS)
        c.box(1860, y + 30, 640, 150, C["green"], dest, F_XS)
        c.arrow((1140, y + 105), (1216, y + 105))
        c.arrow((1780, y + 105), (1856, y + 105))
        c.poly_arrow([(520, 730), (570, 730), (570, y + 105), (616, y + 105)], width=4, head=18)
    c.text((1300, 1440), "物理触摸一出现，正在进行的注入手势立刻取消；链路空闲 2 s，所有注入的按住状态（触摸、按键、手柄）自动松开",
           F_XS, RED)
    c.save("fig4-input.png")


def fig_screencap():
    c = Canvas(2400, 1500, "图5  截屏：电脑按偏移拉取，丢包只重拉一块")
    pc, dev = 500, 1900
    for x, label in ((pc, "eedb.py"), (dev, "吧唧")):
        c.box(x - 230, 150, 460, 110, C["orange"] if x == pc else C["blue"], label, F_S)
        c.dashed((x, 260), (x, 1400))

    def msg(y, a, b, label, color=INK):
        c.arrow((a, y), (b, y), fill=color)
        c.text(((a + b) / 2, y - 34), label, F_XS, color)

    msg(340, pc, dev, "CAPTURE scale=2")
    c.box(dev + 40, 380, 440, 220, C["yellow"], "LVGL 页面：lv_snapshot\n应用直出：抓下一帧合成结果\n缓冲放 PSRAM", F_XS)
    msg(660, dev, pc, "OK size=108578 w=233 h=233 fmt=RGB565")
    msg(780, pc, dev, "READ offset=0 len=4096")
    msg(860, dev, pc, "数据 4096 字节")
    c.text((1200, 960), "⋮  按 offset 循环，CRC 错或超时只重拉这一块  ⋮", F_S, GRAY_INK)
    msg(1060, pc, dev, "RELEASE（或 5 s 不读自动释放）")
    msg(1160, dev, pc, "OK")
    c.box(pc - 230, 1230, 680, 140, C["white"], "转 PNG，圆屏外区域透明\n全尺寸 466×466 约 424 KiB", F_XS)
    c.text((1200, 1440), "BLE 配对码显示期间拒绝截屏，返回 STATUS_PRIVATE", F_XS, RED)
    c.save("fig5-screencap.png")


def fig_security():
    c = Canvas(2600, 1560, "图6  安全层次：发布固件里根本没有这段代码")
    layers = [
        ("lightred", "① 编译开关", "CONFIG_EEBADGE_EEDB 默认 n；只有开发配置 sdkconfig.dev 打开。发布构建不含任何 EEDB 代码，也就不存在可被打开的后门"),
        ("pink", "② 构建隔离", "开发固件只出现在 build-s31-dev/；版本号带 -dev 后缀；INFO 报告 eedb=1\nota.py / flash_all.py 默认只推发布镜像，推 -dev 镜像必须显式 --dev"),
        ("orange", "③ 设备可见", "开发固件状态栏常驻 DEV 角标；电脑连上后角标变色。拿到一台机器就能一眼看出能不能被调试"),
        ("yellow", "④ 能力白名单", "只有输入、截屏、界面、应用启停、状态；不读写内存、NVS、配对密钥、Flash，不旁路 OTA 与验签"),
        ("green", "⑤ 解析与资源", "二进制定长请求、长度先校验；队列有上限、每秒命令数限速；截屏缓冲用完即释放"),
        ("blue", "⑥ 运行时兜底", "链路空闲 2 s 自动松开所有注入；物理触摸优先；配对码显示时拒绝截屏"),
    ]
    y, h, gap = 160, 200, 30
    for i, (color, title, body) in enumerate(layers):
        yy = y + i * (h + gap)
        c.box(100 + i * 30, yy, 2400 - i * 60, h, C[color], None)
        c.text((180 + i * 30, yy + h / 2), title, F_H, anchor="lm")
        c.text((640 + i * 30, yy + h / 2), body, F_XS, anchor="lm", align="left")
    c.save("fig6-security.png")


def fig_build():
    c = Canvas(2600, 1300, "图7  发布与开发两套构建")
    c.box(100, 180, 1150, 1000, C["white"], None)
    c.text((675, 240), "发布（默认）", F_H)
    c.box(160, 320, 1030, 140, C["gray"], "sdkconfig.defaults + .esp32s31", F_S)
    c.box(160, 520, 1030, 140, C["gray"], "build-s31-v2/  →  eebadge.bin（版本 0.0.x）", F_S)
    c.box(160, 720, 1030, 140, C["green"], "CONFIG_EEBADGE_EEDB 未定义\nusb_link 只分流 EEOT", F_S)
    c.box(160, 920, 1030, 180, C["white"], "flash_all.py / ota.py 默认\n上线、给用户的都是它", F_S)
    for y in (460, 660, 860):
        c.arrow((675, y), (675, y + 56))
    c.box(1350, 180, 1150, 1000, C["white"], None, dashed=True, outline=RED)
    c.text((1925, 240), "开发（显式选择）", F_H, RED)
    c.box(1410, 320, 1030, 140, C["purple"], "同上 + sdkconfig.dev\n（CONFIG_EEBADGE_EEDB=y）", F_S)
    c.box(1410, 520, 1030, 140, C["purple"], "build-s31-dev/  →  eebadge.bin（版本 0.0.x-dev）", F_S)
    c.box(1410, 720, 1030, 140, C["yellow"], "usb_link 分流 EEOT + EEDB\n状态栏 DEV 角标", F_S)
    c.box(1410, 920, 1030, 180, C["white"], "flash_all.py --dev / ota.py --dev\n电脑：eedb.py 命令可用", F_S)
    for y in (460, 660, 860):
        c.arrow((1925, y), (1925, y + 56))
    c.text((1300, 1240), "两个构建目录互不覆盖；host 测试检查发布默认配置里没有 EEDB", F_XS, RED)
    c.save("fig7-build.png")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    for fn in (fig_architecture, fig_frame, fig_commands, fig_input, fig_screencap, fig_security, fig_build):
        fn()
        print("ok", fn.__name__)

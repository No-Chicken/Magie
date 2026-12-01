"""生成 PROTOCOL.md 的配图。用法: python gen_figs.py [输出目录]，默认输出到本目录。"""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
FONTS = "C:/Windows/Fonts/"


def font(size, bold=False):
    return ImageFont.truetype(FONTS + ("msyhbd.ttc" if bold else "msyh.ttc"), size)


def mono(size):
    return ImageFont.truetype(FONTS + "consola.ttf", size)


INK = (30, 30, 30)
GRAY_INK = (110, 110, 110)
RED = (200, 40, 40)
C = dict(
    blue=(173, 216, 230), gray=(217, 217, 217), green=(217, 234, 196),
    purple=(220, 213, 232), orange=(252, 213, 180), pink=(244, 204, 204),
    yellow=(255, 236, 179), teal=(178, 223, 219), white=(255, 255, 255),
    dark=(90, 90, 90), lightred=(253, 226, 226),
)
F_TITLE = font(54, True)
F_H = font(42, True)
F = font(38)
F_S = font(32)
F_XS = font(28)


class Canvas:
    def __init__(self, w, h, title=None):
        self.img = Image.new("RGB", (w, h), "white")
        self.d = ImageDraw.Draw(self.img)
        self.w, self.h = w, h
        if title:
            self.text((w / 2, 60), title, F_TITLE)

    def text(self, xy, t, f=F, fill=INK, anchor="mm", align="center"):
        self.d.multiline_text(xy, t, font=f, fill=fill, anchor=anchor, align=align, spacing=10)

    def box(self, x, y, w, h, fill, label=None, f=F, r=26, width=4, outline=INK,
            dividers=(), dashed=False, fill_text=INK):
        if dashed:
            self.d.rounded_rectangle([x, y, x + w, y + h], radius=r, fill=fill)
            self.dashed_rect(x, y, w, h, outline, width)
        else:
            self.d.rounded_rectangle([x, y, x + w, y + h], radius=r, fill=fill, outline=outline, width=width)
        for dx in dividers:
            self.dashed((x + dx, y + 12), (x + dx, y + h - 12))
        if label:
            self.text((x + w / 2, y + h / 2), label, f, fill_text)

    def dashed_rect(self, x, y, w, h, fill, width):
        self.dashed((x, y), (x + w, y), fill=fill, width=width)
        self.dashed((x + w, y), (x + w, y + h), fill=fill, width=width)
        self.dashed((x + w, y + h), (x, y + h), fill=fill, width=width)
        self.dashed((x, y + h), (x, y), fill=fill, width=width)

    def dashed(self, p1, p2, dash=16, gap=12, fill=GRAY_INK, width=4):
        (x1, y1), (x2, y2) = p1, p2
        length = math.hypot(x2 - x1, y2 - y1)
        if length == 0:
            return
        ux, uy = (x2 - x1) / length, (y2 - y1) / length
        t = 0.0
        while t < length:
            e = min(t + dash, length)
            self.d.line([(x1 + ux * t, y1 + uy * t), (x1 + ux * e, y1 + uy * e)], fill=fill, width=width)
            t = e + gap

    def arrow(self, p1, p2, fill=INK, width=5, head=22, dashed=False, both=False):
        if dashed:
            self.dashed(p1, p2, fill=fill, width=width)
        else:
            self.d.line([p1, p2], fill=fill, width=width)
        self._head(p1, p2, fill, head)
        if both:
            self._head(p2, p1, fill, head)

    def _head(self, p1, p2, fill, head):
        (x1, y1), (x2, y2) = p1, p2
        a = math.atan2(y2 - y1, x2 - x1)
        pts = [(x2, y2),
               (x2 - head * math.cos(a - 0.4), y2 - head * math.sin(a - 0.4)),
               (x2 - head * math.cos(a + 0.4), y2 - head * math.sin(a + 0.4))]
        self.d.polygon(pts, fill=fill)

    def poly_arrow(self, pts, fill=INK, width=5, head=22, dashed=False):
        for a, b in zip(pts[:-2], pts[1:-1]):
            if dashed:
                self.dashed(a, b, fill=fill, width=width)
            else:
                self.d.line([a, b], fill=fill, width=width)
        self.arrow(pts[-2], pts[-1], fill, width, head, dashed)

    def brace(self, x1, x2, y, r=22, fill=INK, width=5, up=False):
        mid = (x1 + x2) / 2
        d = self.d
        if not up:
            d.arc([x1, y - r, x1 + 2 * r, y + r], 90, 180, fill=fill, width=width)
            d.line([(x1 + r, y + r), (mid - r, y + r)], fill=fill, width=width)
            d.arc([mid - 2 * r, y + r, mid, y + 3 * r], 270, 360, fill=fill, width=width)
            d.arc([mid, y + r, mid + 2 * r, y + 3 * r], 180, 270, fill=fill, width=width)
            d.line([(mid + r, y + r), (x2 - r, y + r)], fill=fill, width=width)
            d.arc([x2 - 2 * r, y - r, x2, y + r], 0, 90, fill=fill, width=width)
            return mid, y + 2 * r
        d.arc([x1, y - r, x1 + 2 * r, y + r], 180, 270, fill=fill, width=width)
        d.line([(x1 + r, y - r), (mid - r, y - r)], fill=fill, width=width)
        d.arc([mid - 2 * r, y - 3 * r, mid, y - r], 0, 90, fill=fill, width=width)
        d.arc([mid, y - 3 * r, mid + 2 * r, y - r], 90, 180, fill=fill, width=width)
        d.line([(mid + r, y - r), (x2 - r, y - r)], fill=fill, width=width)
        d.arc([x2 - 2 * r, y - r, x2, y + r], 270, 360, fill=fill, width=width)
        return mid, y - 2 * r

    def fields(self, x, y, h, items, gap=14, size_y=None, f=F, sf=F_S):
        """items: (宽, 颜色, 文字, 字节标注)；返回每块的 (x0, x1)。"""
        spans = []
        for w, color, label, size in items:
            self.box(x, y, w, h, C[color], label, f)
            if size:
                self.text((x + w / 2, (size_y or y + h + 34)), size, sf)
            spans.append((x, x + w))
            x += w + gap
        return spans

    def save(self, name):
        self.img.save(os.path.join(OUT, name), optimize=True)


def fig_layers():
    c = Canvas(2400, 1560, "图1  协议分层：吧唧 与 外设")
    rows = [
        ("yellow", "L4 应用层", "子应用（游戏 / 配网）\nGAMEPAD · TEXT · LINK 事件", "手柄：按键 · 摇杆 · 震动\n手机 / 电脑：文本输入框"),
        ("purple", "L3 报文层", "HELLO · WELCOME · BYE\nINPUT_GAMEPAD · NOP · HOST_STATE\nINPUT_TEXT · TEXT_ACK · TEXT_PROMPT", "发送 INPUT_GAMEPAD / INPUT_TEXT\n接收 TEXT_PROMPT / TEXT_ACK"),
        ("green", "L2 会话层", "pogo：在位检测和心跳\nBLE：认证后等待 HELLO", "pogo：在位后发送 HELLO\nBLE：订阅通知后发送 HELLO\n收到 WELCOME OK 后提交输入"),
        ("blue", "L1 链路层", "ver | type | seq | len | payload | crc16", "相同的帧头、长度与 CRC 校验"),
        ("gray", "L0 传输层", "UART + COBS  │  BLE GATT\nSPI / I2C（预留）", "UART + COBS  │  BLE GATT"),
    ]
    notes = ["应用事件", "报文格式", "会话握手", "内帧格式", "UART 或 BLE"]
    c.text((540, 150), "吧唧（ESP32 固件）", F_H)
    c.text((1860, 150), "输入端（手柄 / 底座 MCU / 电脑 / 手机）", F_H)
    y, h, gap = 200, 180, 26
    for i, (color, name, left, right) in enumerate(rows):
        yy = y + i * (h + gap)
        c.box(80, yy, 920, h, C[color])
        c.text((110, yy + h / 2), name, F_H, anchor="lm")
        c.text((640, yy + h / 2), left, F_S)
        c.box(1400, yy, 920, h, C[color])
        c.text((1430, yy + h / 2), name, F_H, anchor="lm")
        c.text((1960, yy + h / 2), right, F_S)
        if i < 4:
            c.arrow((1020, yy + h / 2 + 18), (1380, yy + h / 2 + 18), dashed=True, both=True, fill=GRAY_INK)
            c.text((1200, yy + h / 2 - 22), notes[i], F_XS, GRAY_INK)
        else:
            c.text((1200, yy + h / 2), notes[i], F_XS, RED)
    ty = y + 4 * (h + gap) + h
    pins = ["5V", "RX", "TX", "GND"]
    px0 = 960
    c.d.line([(540, ty), (540, 1360), (px0 - 20, 1360)], fill=INK, width=5)
    c.d.line([(1860, ty), (1860, 1360), (px0 + 3 * 160 + 20, 1360)], fill=INK, width=5)
    c.box(px0 - 60, 1290, 3 * 160 + 120, 140, C["white"], r=30)
    for k, p in enumerate(pins):
        cx = px0 + k * 160
        c.d.ellipse([cx - 30, 1330, cx + 30, 1390], fill=(240, 200, 80), outline=INK, width=4)
        c.text((cx, 1460), p, F_S)
    c.text((1200, 1510), "4pin pogo（引脚名以吧唧视角）", F_XS, GRAY_INK)
    c.text((300, 1430), "虚线 = 逻辑上的对等通信\n实线 = pogo 物理连线（BLE 走无线）", F_XS, GRAY_INK, align="left")
    c.save("fig1-layers.png")


def fig_frame():
    c = Canvas(2600, 1220, "图2  链路帧格式（acc_proto v1）")
    c.text((100, 170), "内帧：与传输方式无关，6..64 字节", F_H, anchor="lm")
    items = [
        (230, "blue", "ver\n0x01", "1Byte"),
        (230, "gray", "type", "1Byte"),
        (230, "green", "seq", "1Byte"),
        (230, "orange", "len\n0..58", "1Byte"),
        (980, "purple", "payload\n报文内容（L3）", "0..58Byte"),
        (330, "pink", "crc16\nLE", "2Byte"),
    ]
    spans = c.fields(100, 330, 170, items)
    mx, my = c.brace(spans[0][0], spans[-1][1], 300, up=True)
    c.text((mx, my - 30), "整帧 = 4 + len + 2 字节，最大 64", F_S)
    mx, my = c.brace(spans[0][0], spans[4][1], 560)
    c.text((mx, my + 34), "CRC-16/CCITT-FALSE 覆盖范围（poly 0x1021, init 0xFFFF, \"123456789\" → 0x29B1）", F_S)

    c.text((100, 760), "UART 线上：COBS 编码后以 0x00 结尾", F_H, anchor="lm")
    x = 100
    for k in range(2):
        c.box(x, 820, 820, 130, C["purple"], "COBS( 内帧 )  ≤ 65 字节", F)
        x += 834
        c.box(x, 820, 150, 130, C["dark"], "0x00", F_H, fill_text=(255, 255, 255))
        x += 164
    c.text((x + 40, 885), "…", F_H)
    c.text((100, 1010), "• COBS 保证帧内没有 0x00，0x00 只当帧尾 → 插拔乱码最多坏一帧，下一个 0x00 处自动重新同步", F_S, anchor="lm")
    c.text((100, 1070), "• 接收：缓冲 > 66 字节仍没见到 0x00 → 丢弃直到下一个 0x00；解码后校验 len、crc、ver，任何一项不符就丢弃整帧", F_S, anchor="lm")
    c.text((100, 1130), "• SPI / I2C（预留）：本身按包传，不做 COBS；固定 64 字节事务，内帧原样放入、不足补 0，type = 0x00 表示空帧", F_S, anchor="lm")
    c.save("fig2-frame.png")


BUTTONS = [
    ("A", "face", "下"), ("B", "face", "右"), ("X", "face", "左"), ("Y", "face", "上"),
    ("LB", "shoulder", ""), ("RB", "shoulder", ""), ("LT", "shoulder", "数字"), ("RT", "shoulder", "数字"),
    ("SELECT", "system", ""), ("START", "system", ""), ("L3", "system", ""), ("R3", "system", ""),
    ("UP", "dpad", ""), ("DOWN", "dpad", ""), ("LEFT", "dpad", ""), ("RIGHT", "dpad", ""),
    ("HOME", "home", "宿主保留"),
] + [("—", "reserved", "保留")] * 7 + [(f"FN{i}", "fn", "功能键") for i in range(1, 9)]
GROUP_COLOR = dict(face="green", shoulder="orange", system="gray", dpad="blue",
                   home="pink", reserved="white", fn="yellow")


def fig_gamepad():
    c = Canvas(2600, 1460, "图3  INPUT_GAMEPAD 报文（type 0x10，外设 → 吧唧）")
    y = 180
    c.box(100, y, 900, 170, C["blue"], "buttons  (u32 LE)\nbit0=A  bit1=B … bit12=UP …", F)
    c.box(1020, y, 960, 170, C["purple"], dividers=(240, 480, 720))
    for k, n in enumerate(["LX", "LY", "RX", "RY"]):
        c.text((1020 + 120 + k * 240, y + 85), n, F_H)
    c.box(2000, y, 500, 170, C["orange"], dividers=(250,))
    c.text((2125, y + 85), "LT", F_H)
    c.text((2375, y + 85), "RT", F_H)
    c.text((550, y + 210), "4Byte", F_S)
    c.text((1500, y + 210), "4 × 1Byte   int8  −127..127\n+X 向右   +Y 向下", F_S)
    c.text((2250, y + 210), "2 × 1Byte   uint8  0..255", F_S)
    mx, my = c.brace(100, 2500, y + 290)
    c.text((mx, my + 34), "payload 固定 10 字节；外设没有的摇杆 / 扳机填 0，没有的按键位填 0", F_S)

    c.text((100, 640), "buttons 位定义（按 W3C Standard Gamepad 顺序，按位置定义：A=下 B=右 X=左 Y=上）", F_H, anchor="lm")
    cw, ch, x0 = 144, 150, 100
    for i, (name, group, sub) in enumerate(BUTTONS):
        row, col = divmod(i, 16)
        x = x0 + col * (cw + 6)
        yy = 700 + row * (ch + 50)
        c.box(x, yy, cw, ch, C[GROUP_COLOR[group]], r=16, width=3)
        c.text((x + 12, yy + 20), str(i), F_XS, GRAY_INK, anchor="lm")
        c.text((x + cw / 2, yy + 80), name, font(34 if len(name) <= 5 else 28, True))
        if sub:
            c.text((x + cw / 2, yy + 122), sub, F_XS, GRAY_INK)
    legend = [("face", "主按键"), ("shoulder", "肩键/扳机"), ("system", "系统/摇杆按下"), ("dpad", "十字键"),
              ("home", "HOME：宿主拦截，子应用永远收不到"), ("reserved", "保留，必须为 0"), ("fn", "DIY 自定义功能键")]
    lx, ly = 100, 1110
    for k, (g, t) in enumerate(legend):
        if k == 4:
            lx, ly = 100, 1180
        c.box(lx, ly, 50, 50, C[GROUP_COLOR[g]], r=10, width=3)
        c.text((lx + 66, ly + 25), t, F_S, anchor="lm")
        lx += 110 + c.d.textlength(t, font=F_S)
    c.text((100, 1290), "• 有模拟扳机的外设，LT/RT ≥ 128 时同时置位数字位 6 / 7；按键消抖由外设负责", F_S, anchor="lm")
    c.text((100, 1345), "• 按键或摇杆变化时立即发送（最快 4ms 一帧，≤ 250Hz）；没有变化时每 100ms 发一次当前状态，兼作心跳", F_S, anchor="lm")
    c.save("fig3-gamepad-report.png")


def fig_session_msgs():
    c = Canvas(2600, 2440, "图4  会话报文 payload")
    rows = [
        ("HELLO  0x01", "外设 → 吧唧", 200, [
            (170, "green", "proto\nminor", "1B"), (160, "green", "caps", "1B"),
            (210, "blue", "vendor\n_id", "2B"), (210, "blue", "product\n_id", "2B"),
            (190, "blue", "fw_ver", "2B"), (270, "orange", "buttons\n_present", "4B"),
            (190, "purple", "axes\n_present", "1B"), (170, "purple", "outputs", "1B"),
            (170, "gray", "name\n_len", "1B"), (250, "gray", "name\nUTF-8", "0..32B"),
        ]),
        ("WELCOME  0x02", "吧唧 → 外设", 570, [
            (300, "pink", "status", "1B"), (300, "green", "proto_minor", "1B"),
            (300, "yellow", "session", "1B"), (300, "gray", "flags = 0", "1B"),
        ]),
        ("HOST_STATE  0x20", "吧唧 → 外设", 880, [
            (300, "orange", "rumble\n0..100", "1B"), (300, "yellow", "led\nbit0..3", "1B"),
            (400, "gray", "reserved = 0", "2B"),
        ]),
        ("BYE  0x03", "双向", 1190, [(300, "gray", "reason", "1B")]),
        ("INPUT_TEXT  0x11", "外设 → 吧唧", 1500, [
            (220, "yellow", "txn", "1B"), (220, "green", "field\n0..3", "1B"),
            (220, "blue", "total\n0..128", "1B"), (220, "blue", "offset", "1B"),
            (420, "orange", "data\nUTF-8 字节片段", "0..54B"),
        ]),
        ("TEXT_ACK  0x21", "吧唧 → 外设", 1810, [
            (220, "yellow", "txn", "1B"), (220, "green", "field", "1B"), (300, "pink", "status", "1B"),
        ]),
        ("TEXT_PROMPT  0x22", "吧唧 → 外设", 2120, [
            (220, "green", "field", "1B"), (220, "pink", "flags", "1B"),
            (220, "blue", "max\n0..128", "1B"), (220, "gray", "label\n_len", "1B"),
            (420, "orange", "label UTF-8", "0..32B"),
        ]),
    ]
    for name, direction, y, items in rows:
        c.box(40, y, 380, 150, C["white"], r=20)
        c.text((230, y + 52), name, font(34, True))
        c.text((230, y + 104), direction, F_XS, GRAY_INK)
        c.fields(440, y, 150, items, gap=10, f=F_S, sf=F_XS)
    c.text((420, 430), "固定 15 字节 + name_len；caps 位：0 GAMEPAD，1 TEXT，2 FOCUS；axes 位：0 LX 1 LY 2 RX 3 RY 4 LT 5 RT；outputs 位：0 震动 1 玩家灯", F_XS, GRAY_INK, anchor="lm")
    c.text((420, 470), "vendor_id = 0x0000 表示 DIY / 未登记；name 只用于日志和 UI，吧唧只保留可打印 ASCII", F_XS, GRAY_INK, anchor="lm")
    c.text((1700, 645), "status：0 OK  1 版本不支持\n2 没有支持的能力  3 忙", F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((1500, 955), "pogo：每 200 ms 发送一次，v1 全 0\npogo 外设 600 ms 未收到活动报文后重新握手\nBLE 通过连接事件检测断开", F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((800, 1265), "reason：0 正常关机  1 错误  2 REHELLO（请重新握手）；外设收到后立即发 HELLO", F_XS, GRAY_INK, anchor="lm")
    c.text((1820, 1575), "按字节偏移连续分片，组装后校验 UTF-8\n空文本发一片，total = offset = 0", F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((1260, 1885), "status：0 OK（已入队）  1 INVALID  2 BUSY\n300 ms 无 ACK 用原 txn 从头重发，最多 3 次", F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((1820, 2195), "flags bit0 = SECRET\nmax = 0 撤销字段", F_XS, GRAY_INK, align="left", anchor="lm")
    c.save("fig4-session-messages.png")


def fig_text_msgs():
    c = Canvas(2600, 1440, "图12  表单式文本报文 payload（Level 8，全部 u8）")
    rows = [
        ("TEXT_PROMPT  0x22", "吧唧 → 外设", 200, [
            (240, "green", "field\n0..3", "1B"), (240, "orange", "flags", "1B"), (240, "blue", "max\n0..128", "1B"),
            (240, "gray", "label\n_len", "1B"), (460, "gray", "label\nUTF-8", "0..32B"),
        ]),
        ("INPUT_TEXT  0x11", "外设 → 吧唧", 590, [
            (240, "yellow", "txn", "1B"), (240, "green", "field\n0..3", "1B"), (240, "blue", "total\n0..128", "1B"),
            (240, "blue", "offset", "1B"), (460, "teal", "data\nUTF-8", "0..54B"),
        ]),
        ("TEXT_ACK  0x21", "吧唧 → 外设", 980, [
            (240, "yellow", "txn", "1B"), (240, "green", "field", "1B"), (260, "pink", "status", "1B"),
        ]),
    ]
    for name, direction, y, items in rows:
        c.box(40, y, 380, 170, C["white"], r=20)
        c.text((230, y + 60), name, font(30, True))
        c.text((230, y + 128), direction, F_XS, GRAY_INK)
        c.fields(440, y, 170, items, gap=10, f=F_S, sf=F_XS)
    c.text((440, 490), "吧唧发布或更新一个字段：flags bit0 SECRET（掩码输入）；max 1..128 为字节上限，0 表示撤销\n"
           "WELCOME OK 后按字段号升序重放全部有效字段；会话中可随时更新",
           F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((440, 880), "外设每次提交分配新 txn，按 offset 升序分片，收齐 total 字节后整体校验与投递\n"
           "空文本发一片（total = offset = 0）；300ms 没收到 TEXT_ACK 用原 txn 从第一片重发，最多三次",
           F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((1240, 1065), "status：0 OK（已投递，应用收到事件 14）\n1 INVALID  2 BUSY（无接收者、字段已撤销或队列满）",
           F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((1300, 1300), "HELLO caps bit1 = TEXT 才交换这三种报文；同一 txn 再次完成时吧唧只重发上次的 ACK", F_XS, GRAY_INK)
    c.save("fig12-text-form-messages.png")


def fig_focus_msgs():
    c = Canvas(2600, 1720, "图10  焦点式文本报文 payload（小端）")
    rows = [
        ("TEXT_FOCUS  0x23", "吧唧 → 外设", 200, [
            (260, "yellow", "rev", "2B"), (220, "green", "state\n0/1", "1B"), (240, "orange", "flags", "1B"),
            (240, "blue", "max", "2B"), (240, "gray", "hint\n_len", "1B"), (420, "gray", "hint\nUTF-8", "0..32B"),
        ]),
        ("TEXT_SET  0x24", "吧唧 → 外设", 590, [
            (260, "yellow", "rev", "2B"), (220, "orange", "flags", "1B"), (240, "purple", "caret\ni16", "2B"),
            (240, "blue", "total", "2B"), (240, "blue", "offset", "2B"), (420, "teal", "data\nUTF-8", "0..49B"),
        ]),
        ("TEXT_EDIT  0x12", "外设 → 吧唧", 920, [
            (260, "yellow", "focus_id", "2B"), (220, "yellow", "id", "2B"), (220, "orange", "flags", "1B"),
            (240, "purple", "caret", "2B"), (240, "blue", "total", "2B"), (240, "blue", "offset", "2B"),
            (420, "teal", "data", "0..47B"),
        ]),
        ("EDIT_ACK  0x25", "吧唧 → 外设", 1290, [
            (260, "yellow", "id", "2B"), (260, "yellow", "rev", "2B"), (260, "pink", "status", "1B"),
        ]),
    ]
    for name, direction, y, items in rows:
        c.box(40, y, 380, 170, C["white"], r=20)
        c.text((230, y + 60), name, font(30, True))
        c.text((230, y + 128), direction, F_XS, GRAY_INK)
        c.fields(440, y, 170, items, gap=10, f=F_S, sf=F_XS)
    c.text((440, 490), "state：1 获得或切换焦点，0 退出（BLUR）；获得焦点时 rev 为本框编号，随后用 TEXT_SET 同步当前值\n"
           "flags：bit0 SECRET，bit1 MULTILINE，高 4 位键盘类型（0x00 文本  0x10 数字  0x20 URL  0x30 ASCII）",
           F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((440, 830), "按 offset 分片，收齐 total 字节后整体替换；caret −1 表示未知\n"
           "SET flags bit0 MASKED：SECRET 只给长度（total），不带 data",
           F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((440, 1170), "focus_id 使用获得焦点时的 rev。EDIT flags：bit0 COMMIT，bit1 CANCEL", F_XS, GRAY_INK, anchor="lm")
    c.text((1360, 1375), "status：0 OK（rev 为改动后版本）\n1 INVALID  2 BUSY（没有焦点或编号已过期）", F_XS, GRAY_INK, align="left", anchor="lm")
    c.text((1300, 1590), "HELLO caps bit2 = FOCUS 才使用这四种报文；整值 ≤ 256 字节，最后写入者胜；吧唧在 WELCOME 后重放当前焦点", F_XS, GRAY_INK)
    c.save("fig10-focus-messages.png")


def fig_focus_sequence():
    c = Canvas(2400, 2200, "图11  焦点式文本时序（手机经 BLE 输入 API Key）")
    lanes = {"guest": 300, "badge": 1100, "phone": 2000}
    names = {"guest": "子应用", "badge": "吧唧固件\n(svc_apps_text / svc_link)", "phone": "手机编辑端"}
    for k, x in lanes.items():
        c.box(x - 230, 120, 460, 130, C["yellow"] if k == "guest" else C["blue"], names[k], F_XS)
        c.dashed((x, 250), (x, 2130), fill=GRAY_INK, width=3)

    def msg(y, a, b, label, dashed=False, color=INK):
        c.arrow((lanes[a], y), (lanes[b], y), fill=color, dashed=dashed)
        c.text(((lanes[a] + lanes[b]) / 2, y - 34), label, F_XS)

    def note(y, x, w, text, color="green", h=90):
        c.box(x - w / 2, y - h / 2, w, h, C[color], text, F_XS, r=14, width=3)

    note(330, 700, 900, "用户点中输入框（手机已绑定）", "gray")
    msg(450, "guest", "badge", "text_focus(SECRET|ASCII, 128, \"API Key\")")
    note(550, 1100, 780, "rev = 5，自动打开 BLE 输入窗口", "green")
    msg(660, "phone", "badge", "HELLO(caps = TEXT | FOCUS)")
    msg(760, "badge", "phone", "WELCOME(OK)")
    msg(860, "badge", "phone", "TEXT_FOCUS(rev 5, state 1, hint \"API Key\")")
    msg(960, "badge", "phone", "TEXT_SET(rev 5, MASKED, total 0)")
    msg(1080, "phone", "badge", "TEXT_EDIT(focus_id 5, id 1, \"s\")")
    msg(1180, "badge", "phone", "EDIT_ACK(id 1, rev 6, OK)")
    msg(1280, "badge", "guest", "EV_EDIT(16)：y = 1 → text_value")
    note(1390, 1100, 1000, "编辑合并：≤ 20 次/秒，最后的值与 COMMIT 必定送达", "yellow")
    msg(1500, "phone", "badge", "TEXT_EDIT(focus_id 5, id 2, \"sk\", COMMIT)")
    msg(1600, "badge", "phone", "EDIT_ACK(id 2, rev 7, OK)")
    msg(1700, "badge", "guest", "EV_EDIT(16)：arg | COMMIT")
    msg(1800, "guest", "badge", "text_blur()")
    msg(1900, "badge", "phone", "TEXT_FOCUS(rev 8, state 0)  退出")
    note(2030, 1300, 1500, "约 1s 后关闭输入窗口并清零焦点；手机有未确认的 EDIT 时丢弃 SET（防回滚）", "pink", 100)
    c.save("fig11-focus-sequence.png")


def fig_sequence():
    c = Canvas(2400, 2060, "图5  连接时序")
    lanes = {"guest": 300, "badge": 1100, "acc": 2000}
    names = {"guest": "子应用", "badge": "吧唧固件\n(svc_accessory)", "acc": "外设"}
    for k, x in lanes.items():
        c.box(x - 200, 120, 400, 130, C["blue"] if k != "guest" else C["yellow"], names[k], F_S)
        c.dashed((x, 250), (x, 2000), fill=GRAY_INK, width=3)

    def msg(y, a, b, label, dashed=False, lost=False, color=INK):
        x1, x2 = lanes[a], lanes[b]
        if lost:
            xm = (x1 + x2) / 2 + 150
            c.arrow((x1, y), (xm, y), fill=RED, dashed=True)
            c.text((xm + 40, y), "×", font(56, True), RED)
        else:
            c.arrow((x1, y), (x2, y), fill=color, dashed=dashed)
        c.text(((x1 + x2) / 2, y - 34), label, F_XS)

    def note(y, x, w, text, color="green", h=90):
        c.box(x - w / 2, y - h / 2, w, h, C[color], text, F_XS, r=14, width=3)

    note(330, 1550, 1400, "插入外设：外设供 5V，外设 TX 推挽输出、空闲为高电平", "gray")
    note(450, 1100, 760, "RX 由下拉变为高电平，持续 10ms → 在位，开始收帧", "green", 100)
    msg(580, "acc", "badge", "HELLO（吧唧刚被唤醒时，首帧可能丢失）", lost=True)
    msg(690, "acc", "badge", "HELLO（每 100ms 重发一次，直到收到 WELCOME）")
    msg(800, "badge", "acc", "WELCOME(status=OK, session=n)")
    note(900, 1550, 1400, "双方进入 ACTIVE", "yellow")
    msg(1010, "badge", "guest", "GAMEPAD(flags=CONNECTED)")
    msg(1120, "acc", "badge", "INPUT_GAMEPAD（按键变化时立即发送，≤ 250Hz）")
    msg(1230, "badge", "guest", "GAMEPAD(buttons, 摇杆, 扳机)")
    msg(1340, "acc", "badge", "INPUT_GAMEPAD（无变化时每 100ms 一次 = 心跳）", dashed=True)
    msg(1450, "badge", "acc", "HOST_STATE（每 200ms 一次 + 变化时立即发）", dashed=True)
    note(1560, 1550, 1400, "拔出外设：RX 被下拉回低电平", "gray")
    note(1700, 1100, 780, "350ms 没收到合法帧 → 松开全部按键\nRX 为低 → ABSENT，重新挂上 GPIO 中断", "pink", 120)
    msg(1830, "badge", "guest", "GAMEPAD(全 0, flags=0)  断开")
    note(1940, 1840, 1040, "外设 600ms 收不到 HOST_STATE → 停止震动，回到发 HELLO", "pink", 90)
    c.save("fig5-sequence.png")


def fig_guest_event():
    c = Canvas(2600, 1200, "图6  外设报告 → 子应用事件映射")
    c.text((100, 170), "INPUT_GAMEPAD（链路上）", F_H, anchor="lm")
    y1 = 220
    c.box(100, y1, 700, 140, C["blue"], "buttons  u32", F)
    c.box(840, y1, 960, 140, C["purple"], dividers=(240, 480, 720))
    for k, n in enumerate(["LX", "LY", "RX", "RY"]):
        c.text((840 + 120 + k * 240, y1 + 70), n, F_H)
    c.box(1840, y1, 440, 140, C["orange"], dividers=(220,))
    c.text((1950, y1 + 70), "LT", F_H)
    c.text((2170, y1 + 70), "RT", F_H)
    c.box(2300, y1, 220, 140, C["green"], "连接\n状态", F_S, dashed=True)

    y2 = 610
    c.box(100, y2, 300, 160, C["gray"], "kind = 8\nGAMEPAD", F_S)
    c.box(430, y2, 520, 160, C["blue"], "x = buttons\nbit16 HOME 恒为 0", F_S)
    c.box(980, y2, 820, 160, C["purple"], dividers=(205, 410, 615))
    for k, n in enumerate(["LX", "LY", "RX", "RY"]):
        c.text((980 + 102 + k * 205, y2 + 80), n, F_H)
    c.box(1830, y2, 690, 160, C["orange"], dividers=(170, 340))
    c.text((1915, y2 + 80), "LT", F_H)
    c.text((2085, y2 + 80), "RT", F_H)
    c.text((2350, y2 + 80), "flags", F_H)
    c.text((1390, y2 + 200), "y：bit0-7 LX · bit8-15 LY · bit16-23 RX · bit24-31 RY（各 int8）", F_XS)
    c.text((2175, y2 + 200), "arg：bit0-7 LT · bit8-15 RT\nbit16 CONNECTED", F_XS)

    for (sx, dx) in [(450, 690), (1320, 1390), (2060, 2000), (2410, 2350)]:
        c.arrow((sx, y1 + 150), (dx, y2 - 10), fill=GRAY_INK)
    c.text((100, y2 + 200), "↑ tinyrt_event(kind, x, y, arg)（子应用收到）", font(34, True), anchor="lm")
    c.text((100, 950), "• 订阅：init 里调用 input_events(原有掩码 | TINYRT_IN_GAMEPAD)，TINYRT_IN_GAMEPAD = 0x100 = 1 << 8", F_S, anchor="lm")
    c.text((100, 1010), "• 每个事件都携带完整状态；按键变化逐个保序投递，只有摇杆变化时合并成最新一帧", F_S, anchor="lm")
    c.text((100, 1070), "• 切换应用时，仍被按住的键在松开之前一律屏蔽（与 KEY1 的规则相同）", F_S, anchor="lm")
    c.text((100, 1130), "• 旧固件不认 0x100 时 input_events 返回错误 → 子应用去掉 0x100 再订阅一次，退回触屏 / IMU 操作", F_S, anchor="lm")
    c.save("fig6-guest-event.png")


def resistor(c, x, y, label, vertical=False):
    if vertical:
        c.box(x - 22, y - 50, 44, 100, C["white"], r=6, width=4)
        c.text((x + 40, y), label, F_XS, anchor="lm")
    else:
        c.box(x - 55, y - 22, 110, 44, C["white"], r=6, width=4)
        c.text((x, y - 50), label, F_XS)


def fig_hardware():
    c = Canvas(2600, 1440, "图7  pogo 接口电气连接")
    c.box(80, 180, 520, 1080, C["blue"])
    c.text((340, 260), "吧唧 ESP32\n3.3V IO", F_H)
    c.box(2000, 180, 520, 1080, C["teal"])
    c.text((2260, 260), "外设 MCU\n3.3V IO", F_H)
    c.box(1180, 220, 240, 1000, C["white"], r=30)
    c.text((1300, 180), "pogo", F_S)
    ys = {"5V": 400, "RX": 580, "TX": 880, "GND": 1120}
    for row in ("RX", "TX"):
        c.d.line([(1170, ys[row]), (1170, ys[row] + 30)], fill=INK, width=3)
    for name, y in ys.items():
        c.d.ellipse([1270, y - 30, 1330, y + 30], fill=(240, 200, 80), outline=INK, width=4)
        c.text((1300, y + 58), name, F_XS)
    # 5V：外设 → 吧唧 VBUS（现原理图 H2 pin = PP_VBUS，经 D3 接 VBUS）
    y = ys["5V"]
    c.text((340, y), "VBUS → PMIC", F_S)
    c.arrow((2000, y), (1335, y))
    c.arrow((1265, y), (600, y))
    c.box(860, y - 32, 220, 64, C["orange"], "D3 DSK24", F_XS, r=8, width=3)
    c.text((970, y + 70), "肖特基防倒灌，阳极朝 pogo", F_XS, GRAY_INK)
    c.text((1660, y - 40), "外设供电", F_XS, GRAY_INK)
    # RX：外设 TX → 吧唧 RX
    y = ys["RX"]
    c.text((340, y - 25), "RX", F_H)
    c.text((340, y + 30), "GPIO47 · U1RXD", F_XS, GRAY_INK)
    c.d.line([(600, y), (1265, y)], fill=INK, width=5)
    c.d.line([(1335, y), (2000, y)], fill=INK, width=5)
    resistor(c, 850, y, "R18 499Ω")
    resistor(c, 1600, y, "499Ω～1k")
    c.d.line([(690, y), (690, y + 70)], fill=INK, width=4)
    resistor(c, 690, y + 120, "内部下拉\n约 45k", vertical=True)
    c.d.line([(660, y + 170), (720, y + 170)], fill=INK, width=5)
    c.box(1110, y + 30, 120, 60, C["pink"], "TVS", F_XS, r=8, width=3)
    c.text((2260, y), "TX\n推挽 空闲高", F_S)
    c.arrow((1900, y), (1800, y), head=18)
    # TX：吧唧 TX → 外设 RX
    y = ys["TX"]
    c.text((340, y - 25), "TX", F_H)
    c.text((340, y + 30), "GPIO46 · U1TXD", F_XS, GRAY_INK)
    c.d.line([(600, y), (1265, y)], fill=INK, width=5)
    c.d.line([(1335, y), (2000, y)], fill=INK, width=5)
    resistor(c, 850, y, "R16 499Ω")
    resistor(c, 1600, y, "499Ω～1k")
    c.d.line([(1840, y), (1840, y - 70)], fill=INK, width=4)
    resistor(c, 1840, y - 120, "上拉\n内部即可", vertical=True)
    c.text((1840, y - 200), "3V3", F_XS)
    c.box(1110, y + 30, 120, 60, C["pink"], "TVS", F_XS, r=8, width=3)
    c.text((2260, y), "RX", F_H)
    c.arrow((640, y), (740, y), head=18)
    # GND
    y = ys["GND"]
    c.text((340, y), "GND", F_H)
    c.d.line([(600, y), (1265, y)], fill=INK, width=7)
    c.d.line([(1335, y), (2000, y)], fill=INK, width=7)
    c.text((2260, y), "GND", F_H)
    c.text((1300, 1320), "TVS 紧贴飞线焊盘：RX/TX 用 PESD5V0S1UL（C85402），5V 用 C383280（同 D2）；串联 499Ω 靠近 MCU，TVS 先泄放、电阻再限流", F_XS)
    c.text((1300, 1380), "吧唧 RX 下拉同时承担在位检测：没插外设时为低电平，插上后被外设 TX 拉高；建议 GND 针做长，最先接通、最后断开", F_XS)
    c.save("fig7-hardware.png")


def fig_fsm():
    c = Canvas(2400, 1240, "图8  吧唧侧 pogo UART 会话状态机")
    st = {"ABSENT": (100, "gray", "ABSENT\n忽略串口数据\nRX 上升沿中断"),
          "WAIT": (980, "green", "WAIT_HELLO\n收帧\n等待 HELLO"),
          "ACTIVE": (1860, "yellow", "ACTIVE\n投递输入\n发送 HOST_STATE")}
    y, w, h = 420, 440, 260
    for k, (x, color, label) in st.items():
        c.box(x, y, w, h, C[color], label, F)
    ax, wx, cx = 100, 980, 1860
    c.arrow((ax + w, y + 70), (wx, y + 70))
    c.text(((ax + w + wx) / 2, y + 20), "RX 高电平 10ms", F_XS)
    c.arrow((wx, y + 190), (ax + w, y + 190))
    c.text(((ax + w + wx) / 2, y + 240), "RX 低电平 50ms", F_XS)
    c.arrow((wx + w, y + 70), (cx, y + 70))
    c.text(((wx + w + cx) / 2, y + 0), "接受 HELLO\n回 WELCOME OK", F_XS)
    c.arrow((cx, y + 190), (wx + w, y + 190))
    c.text(((wx + w + cx) / 2, y + 274), "350 ms 无活动且 RX 为高\n或收到 BYE / 能力不支持\n或 1 秒内 CRC 错误超过 20 次", F_XS)
    c.poly_arrow([(cx + 300, y + h), (cx + 300, y + h + 220), (ax + 220, y + h + 220), (ax + 220, y + h)])
    c.text((1200, y + h + 260), "350ms 无合法帧且 RX 为低（拔出）", F_XS)
    c.poly_arrow([(cx + 100, y), (cx + 100, y - 150), (cx + 340, y - 150), (cx + 340, y)])
    c.text((cx + 130, y - 220), "再次接受 HELLO → 新 session\n旧会话有 GAMEPAD 时先松开全部键", F_XS)
    c.poly_arrow([(wx + 120, y), (wx + 120, y - 150), (wx + 320, y - 150), (wx + 320, y)])
    c.text((wx + 220, y - 220), "收到 INPUT_GAMEPAD 或 INPUT_TEXT\n回 BYE(REHELLO)，每 100 ms 最多一次", F_XS)
    c.text((1200, 1060), "开机时 RX 已为高：跳过等待上升沿，直接开始 10ms 计时", F_S)
    c.text((1200, 1120), "离开 ACTIVE 时清除文本重组和去重状态。", F_S)
    c.text((1200, 1180), "已协商 GAMEPAD 的会话还会投递一次“全部松开 + CONNECTED=0”。", F_S)
    c.save("fig8-fsm.png")


def fig_modules():
    c = Canvas(2600, 1640, "图9  外部输入路径与固件模块")
    x, w = 140, 1500
    layers = [
        ("yellow", "子应用（WASM）：GAMEPAD（kind 8）· TEXT（kind 14）· LINK（kind 15）"),
        ("orange", "tinyrt runtime（子模块）：input_events · text_prompt / text_read\nlink_open / link_close / link_status（REMOTE_INPUT）"),
        ("green", "svc_apps：手柄事件队列（按键变化保序、摇杆合并）\nsvc_apps_text：pogo 与 BLE 文本汇合，只交给当前子应用"),
        ("blue", "svc_accessory：pogo 在位、心跳与输入\nsvc_link：BLE 输入窗口，等待认证连接 120 秒后关闭"),
        ("purple", "acc_proto：帧校验、报文解析、host_session\npogo 使用 COBS 解码，BLE 按 GATT 写入接收内帧"),
        ("gray", "bsp_acc_port：UART 收发 · RX 内部下拉 · 在位上升沿中断\nble_ota / ble_acc：输入 GATT 服务（e415 / e416 / e417）"),
    ]
    y, h, gap = 170, 150, 50
    for i, (color, label) in enumerate(layers):
        yy = y + i * (h + gap)
        c.box(x, yy, w, h, C[color], label, F_S)
        if i < len(layers) - 1:
            c.arrow((x + w / 2, yy + h + gap - 4), (x + w / 2, yy + h + 4), fill=GRAY_INK)
    sx = 1760
    c.box(sx, 170 + 4 * (h + gap) - 40, 760, 230, C["teal"], "pogo 外设固件\n复用 acc_proto 和 device_session", F_S)
    c.arrow((sx - 6, 170 + 4 * (h + gap) + 75), (x + w + 10, 170 + 4 * (h + gap) + 75), dashed=True, fill=GRAY_INK)
    c.box(sx, 170 + 2 * (h + gap) - 40, 760, 230, C["white"], "tools/dev/acc_emulator.py\n用 USB-UART 模拟手柄\ntools/dev/ble_input.py\n电脑经 BLE 输入文本", F_S)
    c.box(sx, 170, 760, 230, C["white"], "tests/host/acc_proto\n主机单元测试 + 模糊测试", F_S)
    c.box(sx, 1270, 760, 240, C["white"], "蓝牙窗口所有权\nsvc_link 通过 svc_transfer 申请和释放\n配对、OTA、图传、安装与输入窗口互斥\nsvc_accessory 独立于传输管理服务", F_S)
    c.text((x + w / 2, 1390), "实线箭头表示输入数据从设备传至前台轻应用。", F_S, GRAY_INK)
    c.save("fig9-modules.png")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    for fn in (fig_layers, fig_frame, fig_gamepad, fig_session_msgs, fig_sequence,
               fig_guest_event, fig_hardware, fig_fsm, fig_modules, fig_focus_msgs, fig_focus_sequence,
               fig_text_msgs):
        fn()
        print("ok", fn.__name__)

#!/usr/bin/env python3
"""EEDB：通过 USB 调试开发固件（类似 adb）。只对 build-s31-dev/ 构建的开发固件有效。

    python tools/cli/eedb.py devices
    python tools/cli/eedb.py status
    python tools/cli/eedb.py --port COM9 pair --address DC:AA:BB:CC:DD:EE --hil-key path/to/board.key
    python tools/cli/eedb.py screencap -o shot.png [--half]
    python tools/cli/eedb.py ui tree | ui page
    python tools/cli/eedb.py tap 233 233 [--hold 600]
    python tools/cli/eedb.py swipe 400 233 60 233 [--ms 250]
    python tools/cli/eedb.py touch down|move|up X Y
    python tools/cli/eedb.py key short|double|long|down|up [--power]
    python tools/cli/eedb.py pad a right [--lx 0 --ly 0 --hold 120] | pad off
    python tools/cli/eedb.py motion AX AY AZ | motion off
    python tools/cli/eedb.py mic record --seconds 5 -o out.wav [--features out.csv] [--gain 24]
    python tools/cli/eedb.py keypad                       # 键盘当手柄（方向键/WASD、J=A、Enter=START）
    python tools/cli/eedb.py apps list | launch APP_ID | stop | remove APP_ID
    python tools/cli/eedb.py install path/to/app.trpkg    # 点"应用大厅 → 添加"，再走 USB 安装
    python tools/cli/eedb.py logcat [--seconds 10]
    python tools/cli/eedb.py reboot
    python tools/cli/eedb.py crashlog

全局参数：--port COMx（只有一台开发设备时自动选择）、--json（结果输出为一行 JSON）、--timeout。
退出码：0 成功；1 设备返回错误；2 连接或超时；3 找不到开发固件。协议与安全规则见 tools/docs/EEDB.md。
"""
import argparse
import asyncio
import json
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'internal'))
import eedb_proto as proto
import _common

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit('pyserial not installed. Run: pip install pyserial')

ESPRESSIF_VID = 0x303A


def open_port(name):
    port = serial.Serial(port=None, baudrate=115200, timeout=0.05, write_timeout=2)
    # 不拉 DTR/RTS，避免像 esptool 那样复位芯片。
    port.dtr = False
    port.rts = False
    port.port = name
    port.open()
    return port


def probe(name, timeout=1.0):
    try:
        port = open_port(name)
    except serial.SerialException:
        return None
    try:
        return proto.Bridge(port, timeout).json(proto.HELLO)
    except (TimeoutError, proto.EedbError, ValueError):
        return None
    finally:
        port.close()


def find_ports():
    return [p.device for p in list_ports.comports() if p.vid == ESPRESSIF_VID]


def connect(args):
    names = [args.port] if args.port else find_ports()
    if args.port:
        return proto.Bridge(open_port(args.port), args.timeout)
    found = [n for n in names if probe(n)]
    if not found:
        raise LookupError('找不到 EEDB 开发固件：确认用 flash_all.py --dev 烧录，USB 线已连接')
    if len(found) > 1:
        raise LookupError(f'有多台开发设备，用 --port 指定：{", ".join(found)}')
    return proto.Bridge(open_port(found[0]), args.timeout)


def emit(args, result, text=None):
    if args.json:
        print(json.dumps(result, ensure_ascii=False))
    elif text is not None:
        print(text)
    elif isinstance(result, (dict, list)):
        print(json.dumps(result, ensure_ascii=False, indent=2))
    elif result is not None:
        print(result)


def save_image(path, w, h, rgb565):
    rgb = proto.rgb565_to_rgb(rgb565)
    try:
        from PIL import Image, ImageDraw
    except ImportError:
        raw = Path(path).with_suffix('.rgb')
        raw.write_bytes(rgb)
        return str(raw)
    image = Image.frombytes('RGB', (w, h), rgb).convert('RGBA')
    # 圆屏外的区域设为透明，图片与实物观感一致。
    mask = Image.new('L', (w, h), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, w - 1, h - 1), fill=255)
    image.putalpha(mask)
    image.save(path)
    return str(path)


def cmd_devices(args):
    rows = []
    for name in find_ports():
        hello = probe(name)
        rows.append({'port': name, 'eedb': bool(hello), **(hello or {})})
    emit(args, rows, '\n'.join(f"{r['port']}  {'EEDB ' + r.get('firmware', '') if r['eedb'] else '（非开发固件）'}" for r in rows) or '没有发现吧唧')


def find_add_card(bridge):
    """大厅末尾的"添加应用"卡：没看到就向左翻，最多 10 页。"""
    for _ in range(10):
        tree = bridge.json(proto.UI_TREE, bytes([64]))
        if tree['page'] != 'apps':
            raise LookupError(f'当前页面是 {tree["page"]!r}，请先进入应用大厅')
        if any(('添加' in n['text'] or 'Add' in n['text']) for n in tree['nodes']):
            return
        bridge.swipe(330, 233, 136, 233, 300)
        time.sleep(0.8)
    raise LookupError('大厅里找不到"添加应用"卡')


def cmd_keypad(args, bridge):
    """键盘当手柄：方向键 / WASD 十字键，J=A，K=B，U=X，I=Y，Enter=START，Backspace=SELECT，Q 退出。
    直接读按键的真实按住状态（GetAsyncKeyState），按多久就按多久，长按跳得更高；
    传统控制台窗口只在前台时读取（切走等于全部松开）；Windows Terminal 的控制台窗口是隐藏的，
    无法判断前台，此时始终读取，运行期间别在其他窗口打字。"""
    import ctypes
    import msvcrt
    user32, kernel32 = ctypes.windll.user32, ctypes.windll.kernel32
    console = kernel32.GetConsoleWindow()
    if console and not user32.IsWindowVisible(console):
        console = 0
    # 虚拟键码 -> 手柄键
    keymap = {0x26: 'up', 0x28: 'down', 0x25: 'left', 0x27: 'right',
              ord('W'): 'up', ord('S'): 'down', ord('A'): 'left', ord('D'): 'right',
              ord('J'): 'a', ord('K'): 'b', ord('U'): 'x', ord('I'): 'y', 0x0D: 'start', 0x08: 'select'}
    sent, last_send = None, 0.0
    print('键盘手柄：方向键/WASD 移动，J 跳(A，按住更高)，K=B，Enter=START，Q 退出')
    bridge.gamepad(0)
    try:
        while True:
            while msvcrt.kbhit():          # 吃掉控制台输入缓冲，免得退出后残留在命令行里
                msvcrt.getch()
            focused = not console or user32.GetForegroundWindow() == console
            if focused and user32.GetAsyncKeyState(ord('Q')) & 0x8000:
                return 0
            held = {name for vk, name in keymap.items() if focused and user32.GetAsyncKeyState(vk) & 0x8000}
            now = time.monotonic()
            buttons = proto.pad_buttons(held)
            # 状态变化立即发；按住时每 0.5 s 重发，避免链路空闲 2 s 被自动松开。
            if buttons != sent or now - last_send > 0.5:
                bridge.gamepad(buttons)
                sent, last_send = buttons, now
            time.sleep(0.01)
    finally:
        bridge.gamepad(connected=False)


def cmd_install(args, bridge):
    """像人一样：在大厅翻到"添加应用"并点开接收窗口，然后交给现有的 USB 安装流程。"""
    if bridge.json(proto.UI_PAGE)['page'] != 'app_install':
        find_add_card(bridge)
        bridge.tap(233, 221)   # 卡片位于圆屏正中
        time.sleep(1.0)
        if bridge.json(proto.UI_PAGE)['page'] != 'app_install':
            raise LookupError('点了"添加应用"但没有进入接收页')
    port_name = bridge.port.port
    bridge.port.close()
    command = [sys.executable, '-X', 'utf8', str(_common.TOOLS / 'cli' / 'app.py'), str(args.package), '--transport', 'usb', '--port', port_name]
    return subprocess.call(command)


def main():
    _common.utf8_console()
    ap = argparse.ArgumentParser(description='EEDB USB 调试桥（仅开发固件）', formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument('--port')
    ap.add_argument('--json', action='store_true')
    ap.add_argument('--timeout', type=float, default=3.0)
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('devices')
    sub.add_parser('status')
    p = sub.add_parser('pair', help='Windows 专用，使用独立 HIL 台架和单板密钥完成首次配对')
    p.add_argument('--address', required=True, help='HIL 台架的蓝牙地址')
    p.add_argument('--hil-key', required=True, type=Path, help='单板 32 字节原始密钥文件的路径')
    sub.add_parser('reboot')
    sub.add_parser('crashlog')
    p = sub.add_parser('screencap'); p.add_argument('-o', '--output', default='screen.png'); p.add_argument('--half', action='store_true')
    p = sub.add_parser('ui'); p.add_argument('what', choices=('tree', 'page')); p.add_argument('--max', type=int, default=64)
    p = sub.add_parser('tap'); p.add_argument('x', type=int); p.add_argument('y', type=int); p.add_argument('--hold', type=int, default=0)
    p = sub.add_parser('swipe'); [p.add_argument(n, type=int) for n in ('x1', 'y1', 'x2', 'y2')]; p.add_argument('--ms', type=int, default=250)
    p = sub.add_parser('touch'); p.add_argument('action', choices=('down', 'move', 'up')); p.add_argument('x', type=int); p.add_argument('y', type=int)
    p = sub.add_parser('key'); p.add_argument('action', choices=tuple(proto.KEY_ACTIONS)); p.add_argument('--power', action='store_true')
    p = sub.add_parser('pad'); p.add_argument('buttons', nargs='*')
    for axis in ('lx', 'ly', 'rx', 'ry'):
        p.add_argument('--' + axis, type=int, default=0)
    p.add_argument('--lt', type=int, default=0); p.add_argument('--rt', type=int, default=0)
    p.add_argument('--hold', type=int, default=0, help='按住多少毫秒后松开；0 表示保持（链路空闲 2 s 自动松开）')
    p = sub.add_parser('motion'); p.add_argument('values', nargs='+')
    p = sub.add_parser('mic').add_subparsers(dest='action', required=True).add_parser('record')
    p.add_argument('--seconds', type=int, required=True)
    p.add_argument('-o', '--output', type=Path, required=True)
    p.add_argument('--features', type=Path)
    p.add_argument('--gain', type=int)
    p = sub.add_parser('apps'); p.add_argument('action', choices=('list', 'launch', 'stop', 'remove')); p.add_argument('app_id', nargs='?')
    sub.add_parser('keypad')
    p = sub.add_parser('install'); p.add_argument('package', type=Path)
    p = sub.add_parser('logcat'); p.add_argument('--seconds', type=float, default=0)
    args = ap.parse_args()

    if args.cmd == 'devices':
        cmd_devices(args)
        return 0
    if args.cmd == 'pair':
        if sys.platform != 'win32' or not args.port:
            ap.error('pair 仅支持 Windows，须显式指定物理 USB 端口 --port COMx')
        if not any(p.device.casefold() == args.port.casefold() and p.vid == ESPRESSIF_VID and p.pid == 0x1001
                   for p in list_ports.comports()):
            ap.error('指定端口不是 Espressif USB Serial/JTAG 设备。')
    try:
        bridge = connect(args)
    except (LookupError, serial.SerialException) as error:
        print(error, file=sys.stderr)
        return 3
    try:
        c = args.cmd
        if c == 'status':
            emit(args, bridge.json(proto.STATUS))
        elif c == 'pair':
            from eedb_hil_pair import pair
            try:
                result = asyncio.run(pair(bridge, args.address, args.hil_key))
            except (ImportError, OSError):
                raise ValueError('无法读取台架密钥或使用 Windows 蓝牙，请检查文件、bleak 和 WinRT。') from None
            emit(args, result, 'Windows 已确认 HIL 台架绑定。')
        elif c == 'reboot':
            bridge.call(proto.REBOOT)
            emit(args, {'ok': True}, '正在重启')
        elif c == 'crashlog':
            try:
                text = bridge.call(proto.CRASHLOG).decode('utf-8', 'replace')
            except proto.EedbError as error:
                if error.status != proto.NOT_FOUND:
                    raise
                text = ''
            emit(args, {'crashlog': text}, text or '没有异常复位记录')
        elif c == 'screencap':
            w, h, data = bridge.capture(2 if args.half else 1)
            path = save_image(args.output, w, h, data)
            emit(args, {'path': path, 'width': w, 'height': h}, f'{path}  {w}x{h}')
        elif c == 'ui':
            emit(args, bridge.json(proto.UI_TREE, bytes([max(1, min(64, args.max))])) if args.what == 'tree' else bridge.json(proto.UI_PAGE))
        elif c == 'mic':
            from mic_record import export
            info = export(bridge, args.seconds, args.output, args.features, args.gain)
            emit(args, info, f"{args.output}  {args.seconds} s  {info['gain_db']} dB  丢失 {info['overrun_count']} 帧")
        elif c == 'tap':
            bridge.tap(args.x, args.y, args.hold)
            emit(args, {'ok': True}, 'ok')
        elif c == 'swipe':
            bridge.swipe(args.x1, args.y1, args.x2, args.y2, args.ms)
            emit(args, {'ok': True}, 'ok')
        elif c == 'touch':
            bridge.touch({'down': 0, 'move': 1, 'up': 2}[args.action], args.x, args.y)
            emit(args, {'ok': True}, 'ok')
        elif c == 'key':
            bridge.key(args.action, args.power)
            emit(args, {'ok': True}, 'ok')
        elif c == 'pad':
            if args.buttons == ['off']:
                bridge.gamepad(connected=False)
            else:
                bridge.gamepad(proto.pad_buttons(args.buttons), args.lx, args.ly, args.rx, args.ry, args.lt, args.rt)
                if args.hold:
                    time.sleep(args.hold / 1000)
                    bridge.gamepad(0)
            emit(args, {'ok': True}, 'ok')
        elif c == 'motion':
            if args.values == ['off']:
                bridge.motion(False)
            else:
                x, y, z = (int(v) for v in args.values)
                bridge.motion(True, x, y, z)
            emit(args, {'ok': True}, 'ok')
        elif c == 'apps':
            if args.action == 'list':
                emit(args, bridge.json(proto.APP_LIST))
            elif args.action == 'stop':
                bridge.call(proto.APP_STOP)
                emit(args, {'ok': True}, 'ok')
            else:
                if not args.app_id:
                    raise ValueError('需要 APP_ID')
                body = bridge.call(proto.APP_LAUNCH if args.action == 'launch' else proto.APP_REMOVE, proto.app_id_field(args.app_id))
                emit(args, {'ok': True, 'session': int.from_bytes(body, 'little') if body else None}, 'ok')
        elif c == 'keypad':
            return cmd_keypad(args, bridge)
        elif c == 'install':
            return cmd_install(args, bridge)
        elif c == 'logcat':
            end = time.monotonic() + args.seconds if args.seconds else None
            while end is None or time.monotonic() < end:
                bridge.reader.feed(bridge.port.read(bridge.port.in_waiting or 1))
                sys.stdout.write(bridge.reader.take_log())
                sys.stdout.flush()
        return 0
    except (proto.EedbError, LookupError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    except (TimeoutError, serial.SerialException) as error:
        print(error, file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        return 130 if args.cmd == 'pair' else 0
    finally:
        if bridge.port.is_open:
            bridge.port.close()


if __name__ == '__main__':
    sys.exit(main())

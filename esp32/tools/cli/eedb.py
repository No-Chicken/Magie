#!/usr/bin/env python3
"""EEDB：通过 USB 调试开发固件（类似 adb）。只对 build-s31-dev/ 构建的开发固件有效。

    python tools/cli/eedb.py devices
    python tools/cli/eedb.py status
    python tools/cli/eedb.py screencap -o shot.png [--half]
    python tools/cli/eedb.py ui tree | ui page
    python tools/cli/eedb.py tap 233 233 [--hold 600]
    python tools/cli/eedb.py swipe 400 233 60 233 [--ms 250]
    python tools/cli/eedb.py touch down|move|up X Y
    python tools/cli/eedb.py key short|double|long|down|up [--power]
    python tools/cli/eedb.py pad a right [--lx 0 --ly 0 --hold 120] | pad off
    python tools/cli/eedb.py motion AX AY AZ | motion off
    python tools/cli/eedb.py apps list | launch APP_ID | stop | remove APP_ID
    python tools/cli/eedb.py install path/to/app.trpkg    # 点"应用大厅 → 添加"，再走 USB 安装
    python tools/cli/eedb.py logcat [--seconds 10]
    python tools/cli/eedb.py reboot

全局参数：--port COMx（只有一台开发设备时自动选择）、--json（结果输出为一行 JSON）、--timeout。
退出码：0 成功；1 设备返回错误；2 连接或超时；3 找不到开发固件。协议与安全规则见 tools/docs/EEDB.md。
"""
import argparse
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


def cmd_install(args, bridge):
    """像人一样：在大厅点"添加"打开接收窗口，然后交给现有的 USB 安装流程。"""
    page = bridge.json(proto.UI_PAGE)['page']
    if page != 'app_install':
        tree = bridge.json(proto.UI_TREE, bytes([64]))
        target = next((n for n in tree['nodes'] if n['text'] in ('+', '添加', 'Add')), None)
        if target is None:
            raise LookupError(f'当前页面 {tree["page"]} 上找不到"添加"按钮；先回到应用大厅')
        bridge.tap(target['x'] + target['w'] // 2, target['y'] + target['h'] // 2)
        time.sleep(1.0)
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
    sub.add_parser('reboot')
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
    p = sub.add_parser('apps'); p.add_argument('action', choices=('list', 'launch', 'stop', 'remove')); p.add_argument('app_id', nargs='?')
    p = sub.add_parser('install'); p.add_argument('package', type=Path)
    p = sub.add_parser('logcat'); p.add_argument('--seconds', type=float, default=0)
    args = ap.parse_args()

    if args.cmd == 'devices':
        cmd_devices(args)
        return 0
    try:
        bridge = connect(args)
    except (LookupError, serial.SerialException) as error:
        print(error, file=sys.stderr)
        return 3
    try:
        c = args.cmd
        if c == 'status':
            emit(args, bridge.json(proto.STATUS))
        elif c == 'reboot':
            bridge.call(proto.REBOOT)
            emit(args, {'ok': True}, '正在重启')
        elif c == 'screencap':
            w, h, data = bridge.capture(2 if args.half else 1)
            path = save_image(args.output, w, h, data)
            emit(args, {'path': path, 'width': w, 'height': h}, f'{path}  {w}x{h}')
        elif c == 'ui':
            emit(args, bridge.json(proto.UI_TREE, bytes([max(1, min(64, args.max))])) if args.what == 'tree' else bridge.json(proto.UI_PAGE))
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
        elif c == 'install':
            return cmd_install(args, bridge)
        elif c == 'logcat':
            end = time.monotonic() + args.seconds if args.seconds else None
            while end is None or time.monotonic() < end:
                bridge.reader.feed(bridge.port.read(bridge.port.in_waiting or 1))
                sys.stdout.write(bridge.reader.take_log())
                sys.stdout.flush()
        return 0
    except proto.EedbError as error:
        print(error, file=sys.stderr)
        return 1
    except (TimeoutError, serial.SerialException) as error:
        print(error, file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        return 0
    finally:
        if bridge.port.is_open:
            bridge.port.close()


if __name__ == '__main__':
    sys.exit(main())

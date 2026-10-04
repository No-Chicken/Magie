"""Unattended input/telemetry exercise for development-console firmware only.

Uses the ordinary service/UI event paths. Requires explicit hardware-test
authorization. Synthetic motion is always disabled on exit.
"""
import argparse
from pathlib import Path
import time


def actions(app):
    result = [(0, 'HOME'), (1, f'LAUNCH {app}')]
    if app == 'demo.wave-sim':
        for index, (x, y) in enumerate(((800, 0), (-800, 0), (0, 800), (0, -800))):
            start = 3 + index * 5
            result.extend(((start, f'MOTION {x} {y} 1000'), (start + 4, 'FRAME')))
        result.extend(((23, 'KEY 1'), (23.12, 'KEY 0'), (26, 'FRAME')))
        for index in range(5):
            start = 28 + index * 6
            result.extend(((start, 'POINTER 3 233 233'),
                           (start + .7, 'POINTER 1 233 233'), (start + 1, 'FRAME')))
        result.extend(((56, 'MOTION off'), (58, 'STATUS')))
    else:
        for index in range(55):
            start = 3 + index * .8
            result.extend(((start, 'KEY 1'), (start + .12, 'KEY 0')))
        result.extend(((49, 'FRAME'), (58, 'STATUS')))
    return sorted(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app-id', choices=('demo.wave-sim', 'demo.sky-hop'), required=True)
    parser.add_argument('--port', default='COM12')
    parser.add_argument('--log', type=Path, required=True)
    args = parser.parse_args()
    import serial
    port = serial.Serial(port=None, baudrate=115200, timeout=.05)
    port.dtr = False
    port.rts = False
    port.port = args.port
    args.log.parent.mkdir(parents=True, exist_ok=True)
    scheduled = actions(args.app_id)
    seen_running = False
    try:
        port.open()
        port.reset_input_buffer()
        with args.log.open('w', encoding='utf-8', buffering=1) as log:
            start = time.monotonic()
            index = 0
            while time.monotonic() - start < 60:
                elapsed = time.monotonic() - start
                while index < len(scheduled) and elapsed >= scheduled[index][0]:
                    command = 'APP_TEST_' + scheduled[index][1]
                    log.write(f'BENCH_SEND at={elapsed:.3f} command={command}\n')
                    port.write((command + '\n').encode('ascii'))
                    index += 1
                text = port.readline().decode('utf-8', errors='replace')
                if text:
                    log.write(text)
                    if 'app=' + args.app_id in text and 'running session=' in text:
                        seen_running = True
                    if any(tag in text for tag in ('APP_TEST', 'APP_PERF', 'APP_GUEST', 'PANEL_PERF')):
                        print(text, end='', flush=True)
        if not seen_running:
            raise RuntimeError('no matching application-start record received')
    finally:
        if port.is_open:
            port.write(b'APP_TEST_MOTION off\nAPP_TEST_POINTER 5 0 0\nAPP_TEST_KEY 0\n')
            port.flush()
            port.close()


if __name__ == '__main__':
    main()

"""USB bench-console driver. Requires CONFIG_TINYRT_TEST_CONSOLE firmware.

Does not flash or erase. 'pair', 'touch', and 'stop' are deliberate device actions;
touch can save application data, and pairing can persist a BLE owner. Run only
within an authorized hardware test. status/frame only request diagnostic output.
"""
import argparse
from pathlib import Path
import sys
import time

COMMANDS={name:'APP_TEST_'+name.upper() for name in
          ('status','frame','pair','touch','stop','hall','add','home','panel','back','key','pointer','launch','remove','motion','ota_channel','scratch','direct')}

def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command',choices=COMMANDS)
    parser.add_argument('arguments',nargs='*',help='command arguments, e.g. launch demo.wave-sim')
    parser.add_argument('--port',default='COM12')
    parser.add_argument('--seconds',type=float,default=3)
    parser.add_argument('--reset',action='store_true',help='explicit hard reset before the command')
    parser.add_argument('--log',type=Path)
    args=parser.parse_args(argv)
    if not 0.2<=args.seconds<=60:parser.error('--seconds must be 0.2..60')
    import serial
    port=serial.Serial(port=None,baudrate=115200,timeout=.1)
    port.dtr=False;port.rts=False;port.port=args.port
    log=None;seen=False
    try:
        if args.log:
            args.log.parent.mkdir(parents=True,exist_ok=True)
            log=args.log.open('w',encoding='utf-8')
        port.open()
        if args.reset:
            from esptool.reset import hard_reset
            hard_reset(port,hold_delay=.2,post_release_delay=.2)
            # Console setup follows display/runtime startup; poll until available.
            deadline=time.monotonic()+25;ready=False
            while time.monotonic()<deadline:
                text=port.readline().decode('utf-8',errors='replace')
                if text:
                    print(text,end='',flush=True)
                    if log:log.write(text)
                if 'APP_TEST READY development_only=1' in text:ready=True;break
            if not ready:raise RuntimeError('test console did not become ready; no command sent')
        else:
            port.reset_input_buffer()
        command=' '.join([COMMANDS[args.command],*args.arguments])
        if len(command)>79 or any('\n' in arg or '\r' in arg for arg in args.arguments):
            raise ValueError('command exceeds the bounded console grammar')
        port.write((command+'\n').encode('ascii'));port.flush()
        deadline=time.monotonic()+args.seconds
        expected='APP_TEST '+('UI' if args.command in ('hall','add','home','panel') else args.command.upper())
        while time.monotonic()<deadline:
            text=port.readline().decode('utf-8',errors='replace')
            if text:
                print(text,end='',flush=True)
                if log:log.write(text)
                if expected in text:seen=True
        if not seen:raise RuntimeError('no matching test-console response; verify firmware and connection')
        return 0
    except Exception as exc:
        print(f'FAILED: {exc}',file=sys.stderr);return 1
    finally:
        if port.is_open:port.close()
        if log:log.close()

if __name__=='__main__':raise SystemExit(main())

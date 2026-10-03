#!/usr/bin/env python3
"""受控 BLE 板测：success / abort / cancel / disconnect / failure。

每次只测一个用例；不会擦素材目录，不会自动重试整个用例。
除 --help 外会实际写入设备。固件只写非运行槽，素材失败可能留下未提交字节。
示例见 tools/BLE_TESTING.md。UI 颜色、触摸结果、重启后持久化仍需观察屏幕/日志。
"""
import argparse
import asyncio
import struct
import sys
import time
from pathlib import Path

from bleak import BleakClient
from assets_push import build_envelope, load_bank, KIND_IMAGE
from ble_ota_proto import (ACK_TIMEOUT_S, CTRL_UUID, OP_ABORT, OP_VERIFY,
                           TARGET_APP, TARGET_ASSET, AckWaiter, DEFAULT_CHUNK,
                           fit_chunk, resolve_address, transfer)


class TestStopped(Exception):
    """预期的主动中止；不继续 FINISH。"""


class DeviceRejected(RuntimeError):
    def __init__(self, opcode, err):
        self.opcode, self.err = opcode, err
        super().__init__(f'device rejected opcode=0x{opcode:02x}, err=0x{err:04x}')


class TestAckWaiter(AckWaiter):
    async def wait_for(self, opcode, timeout=ACK_TIMEOUT_S):
        ok, err, received = await super().wait_for(opcode, timeout)
        # 块长度/CRC 错误允许正常重传；信封/镜像等业务拒绝不能继续灌数据。
        if not ok and not (opcode == OP_VERIFY and err in (0x104, 0x109)):
            raise DeviceRejected(opcode, err)
        return ok, err, received


def make_block_hook(client, waiter, args):
    async def after_block(sent, total):
        if args.delay:
            await asyncio.sleep(args.delay)
        if sent * 100 < total * args.at_percent:
            return
        if args.case == 'abort':
            await client.write_gatt_char(CTRL_UUID, bytes([OP_ABORT]), response=True)
            ok, err, _ = await waiter.wait_for(OP_ABORT)
            if not ok:
                raise DeviceRejected(OP_ABORT, err)
            raise TestStopped('ABORT 已确认，未发送 FINISH；请检查页面并重新进入搜索')
        if args.case == 'disconnect':
            await client.disconnect()
            raise TestStopped('发送端已主动断连，未发送 FINISH')
        if args.case == 'cancel':
            print(f'PAUSE: 已确认 {sent}/{total} 字节。请在 {args.timeout}s 内点击设备「取消」。', flush=True)
            deadline = time.monotonic() + args.timeout
            while client.is_connected:
                if time.monotonic() >= deadline:
                    raise TimeoutError('未观察到设备断连；触摸取消用例不能判定通过')
                await asyncio.sleep(0.1)
            raise TestStopped('已观察到设备断连，未发送 FINISH；请确认屏幕返回 Menu')
    return after_block


async def run(args):
    if args.target == 'asset':
        payload = build_envelope(KIND_IMAGE, args.name) + load_bank(args.file)
        target = TARGET_ASSET
        if args.case == 'failure':
            payload = b'BAD!' + payload[4:]  # 只改内存副本，不修改源素材。
    else:
        payload = Path(args.file).read_bytes()
        if len(payload) < 4096 or payload[0] != 0xe9:
            raise ValueError('不是有效长度的 ESP 固件；正常用例必须使用签名 eebadge.bin')
        target = TARGET_APP
        if args.case == 'failure':
            payload = payload[:len(payload)//2]  # 保留镜像头，截断内容使 FINISH 校验失败。
    address = await resolve_address(args.address)
    print(f'TARGET={address} case={args.case} target={args.target} bytes={len(payload)}', flush=True)
    waiter = TestAckWaiter()
    async with BleakClient(address) as client:
        chunk = await fit_chunk(client, DEFAULT_CHUNK)
        await client.start_notify(CTRL_UUID, waiter.handle)
        try:
            result = await transfer(client, waiter, payload, chunk, target=target,
                                    after_block=make_block_hook(client, waiter, args))
        except TestStopped as exc:
            print(f'协议检查完成：{exc}')
            return
        except DeviceRejected as exc:
            expected = 0x102 if target == TARGET_ASSET else 0x1502
            if args.case != 'failure' or exc.err != expected:
                raise
            print(f'已观察到预期业务拒绝：{exc}。请确认红色失败页；这不是屏幕验收结论。')
            return
        if args.case != 'success':
            raise RuntimeError(f'用例未按预期中止/失败，FINISH 返回 {result}，请检查设备')
        if not result[0]:
            raise RuntimeError(f'传输失败：{result}')
        print('FINISH 成功。请观察蓝色按钮及 5 秒倒计时，并确认重启/返回与素材持久化。')


def main():
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--target', choices=['asset', 'firmware'], required=True)
    parser.add_argument('--file', required=True, help='EEGF bank 或签名 eebadge.bin')
    parser.add_argument('--address', required=True, help='先只读扫描确认目标地址')
    parser.add_argument('--case', choices=['success','abort','cancel','disconnect','failure'], required=True)
    parser.add_argument('--name', default='demopic1_test')
    parser.add_argument('--at-percent', type=int, default=30, help='中止/暂停阈值，取下一个已确认块边界')
    parser.add_argument('--delay', type=float, default=0.5, help='每块确认后等待秒数，方便观察')
    parser.add_argument('--timeout', type=float, default=30, help='等待触摸取消的最长秒数')
    args = parser.parse_args()
    if not 1 <= args.at_percent <= 99 or args.delay < 0 or not 0 < args.timeout <= 300:
        parser.error('at-percent 需为 1..99，delay >= 0，timeout 需为 (0,300]')
    try:
        asyncio.run(run(args))
    except KeyboardInterrupt:
        print('人为中断，本次不判通过。')
        return 130
    except Exception as exc:
        print(f'测试未通过：{exc}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

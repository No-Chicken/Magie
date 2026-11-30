#!/usr/bin/env python3
"""The PC half of the ble_ota protocol: constants, ACK plumbing, block loop.

Why this is a module and not copy-pasted into each pusher: the constants below
must match components/ble_ota/include/ble_ota.h byte for byte, and there are now
two things to push (firmware and assets) over the *same* channel. Two copies
means two places to forget, and the symptom of a mismatch is the least
informative one available -- "connects fine, but START fails".

Both pushers therefore differ only in what bytes they hand to transfer() and
which target they name; everything about chunking, CRC, retransmission and
progress lives here exactly once.

Requires the `bleak` package (pip install bleak). On this machine that is
a Python that has it -- the ESP-IDF venv has esptool and PIL but no bleak.

Security note: TinyRT-capable firmware requires a physically authorized,
MITM-protected LE Secure Connections bond for all writes. Add --pair to either
firmware/assets sender for the first connection, or pair using the OS first.
Signatures remain a separate authenticity check. Legacy firmware versions
may still expose their original unpaired channel.
"""
import asyncio
import struct
import sys
import time
import zlib

try:
    from bleak import BleakScanner
except ImportError:
    sys.exit("bleak not installed. Run: pip install bleak")

# --- 必须与 components/ble_ota/include/ble_ota.h 逐字节一致 ---
#
# 头文件里是 C 的字节数组字面量（小端在空口上的排列），这里是标准的 UUID 字符串
# 形式。两者的字节顺序是反的：BLE_OTA_SVC_UUID128 的第一个字节 0x6f 是这个字符串
# 的最后两位。改头文件里的 UUID 一定要同步改这里。
SVC_UUID  = "5377e411-0c9d-42a7-194b-5e8c71d23a6f"
CTRL_UUID = "5377e412-0c9d-42a7-194b-5e8c71d23a6f"
DATA_UUID = "5377e413-0c9d-42a7-194b-5e8c71d23a6f"

OP_START  = 0x01
OP_FINISH = 0x02
OP_ABORT  = 0x03
OP_VERIFY = 0x04
OP_ERASE  = 0x05

OP_NAMES = {OP_START: "START", OP_FINISH: "FINISH", OP_ABORT: "ABORT",
            OP_VERIFY: "VERIFY", OP_ERASE: "ERASE"}

# ble_ota_target_t：START 里那个可选的 u8，决定设备把字节交给哪个 sink。
# 省略它等于 TARGET_APP —— 只刷固件的旧脚本因此不用改。
TARGET_APP   = 0
TARGET_ASSET = 1
TARGET_PACKAGE = 2

# ble_ota_ack_t：<opcode:u8, ok:u8, err:u16, received:u32>，packed 小端 8 字节。
# received 是「已校验并落 flash 的字节数」，也就是重传时该回退到的位置。
ACK_FORMAT = "<BBHI"
ACK_SIZE = struct.calcsize(ACK_FORMAT)

# 必须和 ble_ota.h 的 BLE_OTA_CHUNK_SIZE 一致 —— 设备的块缓冲就这么大，灌超了它会
# 在 VERIFY 时回 ESP_ERR_INVALID_SIZE，表现是「每块都失败」。
CHUNK_SIZE = 32 * 1024

# 一块最多重传几次。连着这么多次都对不上就不是偶发丢包了（多半是 MTU/分片大小
# 有问题，或者环境干扰太强），继续重试只是白费时间。
MAX_CHUNK_RETRIES = 5

# 单次 ATT 写入负载上限为协商 MTU 减 3；480 字节为默认分片大小。
# 部分 WinRT 适配器报告的 MTU 高于实际可写负载，默认值为此保留余量。
# 分片大小决定每块的写入次数，流控和重传以 CHUNK_SIZE 块为单位。
DEFAULT_CHUNK = 480

# 等一条 ACK 的超时。FINISH 那条要等 esp_ota_end() 验完签名，RSA-3072 在 240 MHz
# 上大约几百毫秒，加上镜像摘要的时间；30 s 是给足余量，不是预期耗时。
ACK_TIMEOUT_S = 30.0

# 扫描时长。5 s 足够：设备在 OTA 页上是持续广播的，不是省电的间歇广播。
SCAN_TIMEOUT_S = 5.0


class AckWaiter:
    """收集 control 上的 notify，让发送方能按 opcode 等对应的那一条。

    不能简单地「发完就读下一条 notify」：设备在传输失败时会主动推一条
    ABORT 的 ACK，它可能在我们等 VERIFY 或 FINISH 的 ACK 时先到。按 opcode 匹配
    才不会把这两者搞混。
    """

    def __init__(self):
        self._queue = asyncio.Queue()

    def handle(self, _sender, data: bytearray):
        if len(data) != ACK_SIZE:
            print(f"  ! ACK 长度异常 ({len(data)} != {ACK_SIZE})，忽略")
            return
        opcode, ok, err, received = struct.unpack(ACK_FORMAT, bytes(data))
        self._queue.put_nowait((opcode, bool(ok), err, received))

    async def wait_for(self, opcode: int, timeout: float = ACK_TIMEOUT_S):
        """等 `opcode` 的 ACK。中途收到的别的 ACK 打印出来但不返回。"""
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"等 {OP_NAMES.get(opcode, opcode)} 的 ACK 超时")
            ack_op, ok, err, received = await asyncio.wait_for(
                self._queue.get(), timeout=remaining)
            if ack_op == opcode:
                return ok, err, received
            # 不是在等的那条。设备主动 ABORT 时会走到这里，那是致命的，得说出来。
            name = OP_NAMES.get(ack_op, f"0x{ack_op:02x}")
            print(f"  ! 收到意外的 {name} ACK: ok={ok} err=0x{err:04x} "
                  f"received={received}")
            if ack_op == OP_ABORT:
                raise RuntimeError(
                    f"设备作废了这次传输 (err=0x{err:04x}，已收 {received} 字节)")


async def scan(timeout: float = SCAN_TIMEOUT_S):
    """返回所有在广播 OTA service 的设备。

    按 service UUID 过滤而不是按名字：名字会重（"Magie" 谁都能广播），
    UUID 是这个协议自己的。
    """
    print(f"扫描 {timeout:.0f}s ...")
    devices = await BleakScanner.discover(timeout=timeout, return_adv=True)
    found = []
    for device, adv in devices.values():
        uuids = [u.lower() for u in (adv.service_uuids or [])]
        if SVC_UUID.lower() in uuids:
            found.append((device, adv))
    return found


async def resolve_address(address: str | None) -> str:
    """给定地址就原样返回，没给就扫一遍并要求结果唯一。"""
    if address is not None:
        return address
    found = await scan()
    if not found:
        sys.exit("没找到设备。请打开对应的接收页；首次连接请先在「设置 → 蓝牙配对」完成配对。")
    if len(found) > 1:
        print("找到多个，用 --address 指定一个：")
        for device, _ in found:
            print(f"  {device.address}  {device.name}")
        sys.exit(1)
    device, _ = found[0]
    print(f"找到 {device.name} @ {device.address}")
    return device.address


async def pair_for_transfer(address: str):
    """Use the same authenticated OS bond as package installs; never unpair."""
    print("首次配对请在设备的「设置 → 蓝牙配对」点「开始配对」，保持该页打开。电脑提示时输入设备显示的六位配对码。")
    if sys.platform == "win32":
        from tinyrt_push import windows_pair
        await windows_pair(address)
    else:
        from bleak import BleakClient
        async with BleakClient(address, pair=True, timeout=60):
            pass


async def fit_chunk(client, chunk_size: int, *, timeout: float = 3.0) -> int:
    """有界等待协商，按数据特征的无响应写上限选择分片。

    WinRT 刚连接时可能仍报告 23，随后才更新为 517。BlueZ 的 mtu_size
    也可能一直是 23，因此优先使用特征自身的写入上限；旧设备超时回退。
    """
    if chunk_size <= 0:
        raise ValueError("分片大小必须大于 0")
    services = getattr(client, 'services', None)
    characteristic = services.get_characteristic(DATA_UUID) if services is not None else None
    deadline = time.monotonic() + timeout
    while True:
        if not getattr(client, 'is_connected', True):
            raise ConnectionError("等待 BLE 分片协商时连接已断开")
        usable = (characteristic.max_write_without_response_size if characteristic is not None
                  else max(client.mtu_size - 3, 20))
        remaining = deadline - time.monotonic()
        if usable > 20 or chunk_size <= usable or remaining <= 0:
            break
        await asyncio.sleep(min(.1, remaining))
    if usable <= 20 and chunk_size > usable:
        print("  BLE 协商未提供更大的写入上限，使用 20 字节兼容分片")
    print(f"  BLE 无响应写上限 {usable} 字节，传输分片 {min(chunk_size, usable)} 字节")
    if chunk_size > usable:
        return usable
    return chunk_size


async def erase(client, waiter, target: int):
    """清空一个 target 的存储。返回 (ok, err, received)。

    ERASE 不涉及 START/FINISH，所以它不走 transfer()：没有字节、没有块、没有
    进度。设备侧同样把它挡在传输状态机之外 —— 传输进行中会回
    ESP_ERR_INVALID_STATE，要先 ABORT。

    擦一个扇区在设备上是几毫秒的事，但 ACK 仍然用默认超时：唯一的变量是对端有没有
    在忙别的，而那与擦除本身的耗时无关。
    """
    await client.write_gatt_char(
        CTRL_UUID, struct.pack("<BB", OP_ERASE, target), response=True)
    return await waiter.wait_for(OP_ERASE)


async def transfer(client, waiter, payload: bytes, chunk_size: int,
                   target: int = TARGET_APP, *, after_block=None):
    """把 payload 推完并 FINISH。返回 FINISH 的 (ok, err, received)。

    FINISH 的结果刻意不在这里判死：固件那边失败是签名问题（要提示传错了
    unsigned 版本），素材那边失败是容量或信封问题，两种提示词完全不同。
    """
    total = len(payload)

    # START + u32 小端总长度 [+ u8 target]。声明长度让设备能算百分比，也让它按实际
    # 大小擦 flash 而不是走 OTA_WITH_SEQUENTIAL_WRITES；素材那边更是必须有长度
    # 才能在 begin 里一次擦完。
    #
    # target == APP 时**不发**那个字节，而不是发一个 0：ble_ota.h 定义省略即 APP，
    # 所以两者对新固件完全等价，但只有省略才能推给还不认识 target 的旧固件 ——
    # 而「把带 target 的新固件刷上去」这件事本身就得先跑在旧固件上。发 0 会让那次
    # START 因长度不符被拒，把升级路径堵死。
    if target == TARGET_APP:
        pkt = struct.pack("<BI", OP_START, total)
    else:
        pkt = struct.pack("<BIB", OP_START, total, target)
    await client.write_gatt_char(CTRL_UUID, pkt, response=True)
    ok, err, _ = await waiter.wait_for(OP_START)
    if not ok:
        # 0x0106 = ESP_ERR_NOT_SUPPORTED：那个 target 没有 sink 注册，
        # 也就是设备固件比这个脚本旧。
        hint = ("\n  提示: ESP_ERR_NOT_SUPPORTED —— 设备上没有 target "
                f"{target} 的接收方，固件可能比脚本旧") if err == 0x0106 else ""
        sys.exit(f"START 被拒: err=0x{err:04x}{hint}")
    print("START 已确认，开始传输")

    sent = 0
    started = time.monotonic()
    total_retries = 0
    while sent < total:
        block = payload[sent:sent + CHUNK_SIZE]
        # 设备用 esp_rom_crc32_le(0, ...)，那是标准的 CRC-32/ISO-HDLC，和
        # zlib.crc32 同一个多项式和同一个初值处理，所以两边直接可比。
        want_crc = zlib.crc32(block) & 0xFFFFFFFF

        for attempt in range(MAX_CHUNK_RETRIES + 1):
            # 连续灌，不等任何响应。这是提速的全部来源：每个包省掉一次
            # 76 ms 的往返（那 74 ms 是 PC 端 BLE 栈的固有延迟，见 ble_ota.h）。
            for off in range(0, len(block), chunk_size):
                await client.write_gatt_char(
                    DATA_UUID, block[off:off + chunk_size], response=False)

            # 对账。设备只有在长度和 CRC 都对上之后才把这块落 flash，失败时它
            # 不动任何状态 —— 所以重传就是原样再灌一遍，不需要额外的复位命令。
            await client.write_gatt_char(
                CTRL_UUID,
                struct.pack("<BII", OP_VERIFY, len(block), want_crc),
                response=True)
            ok, err, received = await waiter.wait_for(OP_VERIFY)
            if ok:
                break

            total_retries += 1
            # 0x0104 = ESP_ERR_INVALID_SIZE（丢包，长度不符）
            # 0x0109 = ESP_ERR_INVALID_CRC（内容/顺序不符，罕见）
            if attempt == MAX_CHUNK_RETRIES:
                sys.exit(f"\n第 {sent // CHUNK_SIZE} 块重传 {MAX_CHUNK_RETRIES}"
                         f" 次仍失败 (err=0x{err:04x})。"
                         f"\n  试试 --chunk 244 减小分片，或缩短设备距离。")
            print(f"\n  第 {sent // CHUNK_SIZE} 块校验失败 "
                  f"(err=0x{err:04x}，设备已收 {received})，重传 "
                  f"{attempt + 1}/{MAX_CHUNK_RETRIES}")

        sent += len(block)
        # 仅测试入口传入：在已确认落盘的块边界暂停/中止，且一定早于 FINISH。
        if after_block is not None:
            await after_block(sent, total)

        elapsed = time.monotonic() - started
        rate = sent / elapsed / 1024 if elapsed > 0 else 0
        pct = sent * 100 / total
        eta = (total - sent) / (sent / elapsed) if sent and elapsed else 0
        print(f"\r  {pct:5.1f}%  {sent}/{total}  "
              f"{rate:.1f} KB/s  剩余 {eta:.0f}s  重传 {total_retries}   ",
              end="", flush=True)
    print()

    elapsed = time.monotonic() - started
    print(f"传输完成，用时 {elapsed:.1f}s "
          f"（平均 {total / elapsed / 1024:.1f} KB/s，重传 {total_retries} 块）")

    await client.write_gatt_char(
        CTRL_UUID, struct.pack("<B", OP_FINISH), response=True)
    return await waiter.wait_for(OP_FINISH)

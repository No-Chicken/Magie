"""Export the development bridge's 10 ms microphone blocks."""
import csv
import json
import struct
import time
import wave
from contextlib import ExitStack
from pathlib import Path
from tempfile import NamedTemporaryFile

import eedb_proto as proto

FRAME = struct.Struct('<IIhh10H')
BLOCK = struct.Struct('<320s32sII')
COLUMNS = ('seq', 't_ms', 'rms_db_q8', 'floor_db_q8', 'peak', 'zcr',
           'band0_q15', 'band1_q15', 'band2_q15', 'band3_q15',
           'flatness_q15', 'pitch_hz_q4', 'pitch_conf_q15', 'flags')


def _mark(runs, block):
    start = block * 160
    if runs and runs[-1][1] == start:
        runs[-1][1] += 160
    else:
        runs.append([start, start + 160])


def export(bridge, seconds, output, features=None, gain=None):
    if not 1 <= seconds <= (0xffffffff - 36) // 32000:
        raise ValueError('录音长度超出 PCM16 WAV 的范围')
    if gain is not None and not 0 <= gain <= 42:
        raise ValueError('麦克风增益范围为 0..42 dB')
    output = Path(output)
    outputs = [output, output.with_suffix('.json')]
    if features:
        outputs.append(Path(features))
    if len({p.resolve() for p in outputs}) != len(outputs):
        raise ValueError('WAV、JSON、CSV 需要不同的路径')
    info = bridge.json(proto.HELLO)
    firmware, serial = info.get('firmware'), info.get('serial')
    if not firmware or not serial:
        raise ValueError('开发固件缺少麦克风录音设备信息')
    blocks = seconds * 100
    next_block = 0
    with ExitStack() as cleanup:
        # 录音中断时保留已有的同名输出，临时文件和设备端缓冲同时回收。
        staged = []
        for path in outputs:
            with NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
                staged.append(Path(tmp.name))
            cleanup.callback(staged[-1].unlink, missing_ok=True)
        with ExitStack() as files:
            wav = files.enter_context(wave.open(str(staged[0]), 'wb'))
            wav.setparams((1, 2, 16000, 0, 'NONE', 'not compressed'))
            writer = None
            if features:
                writer = csv.writer(files.enter_context(staged[2].open('w', newline='', encoding='utf-8')))
                writer.writerow(COLUMNS)
            applied, = struct.unpack('<B', bridge.call(proto.MIC_START,
                struct.pack('<IbB', blocks, -1 if gain is None else gain, bool(features))))
            sidecar = dict(firmware=firmware, serial=serial, gain_db=applied,
                           rate_hz=16000, start_ms=None, playback=[], settling=[], overrun=[],
                           gaps=[], gain_changes=[],
                           overrun_count=0)
            current_gain = applied
            deadline = time.monotonic() + bridge.timeout + 2
            try:
                for payload in bridge.mic_batches():
                    if len(payload) < 5 or (len(payload) - 5) % BLOCK.size:
                        raise ValueError('无效的 MIC_READ 长度')
                    lost, done = struct.unpack_from('<IB', payload)
                    sidecar['overrun_count'] = lost
                    for pcm, raw_frame, gain_flags, index in BLOCK.iter_unpack(payload[5:]):
                        db, extra_flags = gain_flags & 0xffff, gain_flags >> 16
                        if not next_block <= index < blocks or db > 42:
                            raise ValueError('无效的录音序号或增益')
                        frame = FRAME.unpack(raw_frame)
                        if next_block < index:
                            sidecar['gaps'].append([next_block * 160, index * 160])
                            for _ in range(next_block, index):
                                wav.writeframesraw(bytes(320))
                        if sidecar['start_ms'] is None:
                            sidecar['start_ms'] = (frame[1] - (index + 1) * 10) & 0xffffffff
                        if db != current_gain:
                            sidecar['gain_changes'].append([index * 160, db])
                            current_gain = db
                        if frame[-1] & 1:
                            _mark(sidecar['playback'], index)
                        if extra_flags & 8:
                            _mark(sidecar['settling'], index)
                        if extra_flags & 4:
                            _mark(sidecar['overrun'], index)
                        wav.writeframesraw(pcm)
                        if writer:
                            writer.writerow(frame)
                        next_block = index + 1
                        deadline = time.monotonic() + bridge.timeout + 2
                    if done:
                        if next_block != blocks:
                            raise ValueError('设备提前结束录音')
                        break
                    if time.monotonic() > deadline:
                        raise TimeoutError('未收到新的麦克风采样')
            finally:
                bridge.call(proto.MIC_CLOSE)
        staged[1].write_text(json.dumps(sidecar, indent=2) + '\n', encoding='utf-8')
        for tmp, path in zip(staged, outputs):
            tmp.replace(path)
    return sidecar

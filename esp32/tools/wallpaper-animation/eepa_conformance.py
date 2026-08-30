#!/usr/bin/env python3
"""Standard-library conformance utility for raw EEPA v2 and Transfer v2."""
from __future__ import annotations

import argparse
import base64
import binascii
import hashlib
import json
import struct
import sys
import zlib
from pathlib import Path
from typing import List

WIDTH = HEIGHT = 466
STRIDE = 932
FRAME_BYTES = 434_312
MIN_FRAMES = 2
MAX_FRAMES = 12
MIN_FRAME_TICKS = 100
MAX_TICKS = 12_000
MAX_BYTES = 5_242_880
HEADER_BYTES = 64
DIRECTORY_BYTES = 16
FORMAT_VERSION = 2
PIXEL_FORMAT = 1
TRANSFER_ID = 0x01020304
CHUNK_SIZE = 192
DEFAULT_NAME = "Blink"


class EepaError(ValueError):
    pass


def crc32(data: bytes) -> int:
    """Return CRC-32/ISO-HDLC using the standard reflected representation."""
    return zlib.crc32(data) & 0xFFFFFFFF


def u16(data: bytes, offset: int) -> int:
    return struct.unpack_from("<H", data, offset)[0]


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def canonical_payload_offset(frame_count: int) -> int:
    return HEADER_BYTES + frame_count * DIRECTORY_BYTES


def canonical_total_length(frame_count: int) -> int:
    return canonical_payload_offset(frame_count) + frame_count * FRAME_BYTES


def _raw_frames(frame_count: int) -> List[bytes]:
    black = bytes(FRAME_BYTES)
    red_first_pixel = b"\x00\xf8" + bytes(FRAME_BYTES - 2)
    return [black, red_first_pixel] + [black] * (frame_count - 2)


def build_fixture_bytes(variant: str = "valid", frame_duration: int = 100,
                        frame_count: int = 2) -> bytes:
    """Build deterministic raw frames, including deliberate invalid variants."""
    if variant == "thirteen-frames":
        frame_count = 13
    if frame_count < MIN_FRAMES or frame_count > MAX_FRAMES:
        if variant != "thirteen-frames" or frame_count != 13:
            raise EepaError("fixture frame count is outside supported bounds")
    if frame_duration < MIN_FRAME_TICKS:
        raise EepaError("fixture frame duration is outside supported bounds")
    total_ticks = frame_count * frame_duration
    if total_ticks > MAX_TICKS:
        raise EepaError("fixture total duration is outside supported bounds")

    frames = _raw_frames(frame_count)
    payload_offset = canonical_payload_offset(frame_count)
    total_length = canonical_total_length(frame_count)
    header = bytearray(HEADER_BYTES)
    header[:4] = b"EEPA"
    header[4] = FORMAT_VERSION
    header[5] = PIXEL_FORMAT
    struct.pack_into("<HHHH", header, 8, WIDTH, HEIGHT, frame_count,
                     DIRECTORY_BYTES)
    struct.pack_into("<IIIII", header, 16, total_ticks, HEADER_BYTES,
                     payload_offset, total_length, FRAME_BYTES)
    struct.pack_into("<I", header, 36, crc32(header[:36]))

    directory = bytearray(frame_count * DIRECTORY_BYTES)
    for index, frame in enumerate(frames):
        offset = payload_offset + index * FRAME_BYTES
        struct.pack_into("<IIHHI", directory, index * DIRECTORY_BYTES,
                         offset, FRAME_BYTES, frame_duration, 0, crc32(frame))
    package = bytearray(header + directory + b"".join(frames))

    if variant == "bad-header-crc":
        package[36] ^= 1
    elif variant == "bad-frame-crc":
        package[HEADER_BYTES + DIRECTORY_BYTES + 12] ^= 1
    elif variant == "truncated-frame":
        del package[-1]
    elif variant == "trailing-byte":
        package.append(0)
    elif variant not in ("valid", "thirteen-frames"):
        raise EepaError("unknown fixture variant")
    return bytes(package)


def inspect_bytes(package: bytes) -> dict:
    """Independently validate every raw EEPA v2 formula and frame CRC."""
    if len(package) < HEADER_BYTES:
        raise EepaError("package shorter than 64-byte header")
    if package[:4] != b"EEPA":
        raise EepaError("bad magic")
    if package[4] != FORMAT_VERSION:
        raise EepaError("unsupported EEPA version")
    if package[5] != PIXEL_FORMAT:
        raise EepaError("unsupported pixel format")
    if any(package[6:8]):
        raise EepaError("header reserved bytes are nonzero")

    width, height, frame_count, directory_bytes = struct.unpack_from(
        "<HHHH", package, 8)
    (duration_ticks, directory_offset, payload_offset, total_length,
     frame_bytes, header_crc) = struct.unpack_from("<IIIIII", package, 16)
    if width != WIDTH or height != HEIGHT:
        raise EepaError("canvas dimensions are not canonical")
    if not MIN_FRAMES <= frame_count <= MAX_FRAMES:
        raise EepaError("frame count is outside 2..12")
    if directory_bytes != DIRECTORY_BYTES or directory_offset != HEADER_BYTES:
        raise EepaError("directory header is not canonical")
    if frame_bytes != FRAME_BYTES:
        raise EepaError("frame bytes are not canonical")
    if any(package[40:HEADER_BYTES]):
        raise EepaError("header reserved bytes are nonzero")
    if crc32(package[:36]) != header_crc:
        raise EepaError("header CRC32 mismatch")

    expected_payload = canonical_payload_offset(frame_count)
    expected_total = canonical_total_length(frame_count)
    if payload_offset != expected_payload:
        raise EepaError("payload offset is not canonical")
    if total_length != expected_total or len(package) != expected_total:
        raise EepaError("total length rejects truncation or trailing bytes")
    if total_length > MAX_BYTES:
        raise EepaError("package exceeds 5242880-byte limit")

    frames = []
    duration_sum = 0
    for index in range(frame_count):
        entry_offset = HEADER_BYTES + index * DIRECTORY_BYTES
        frame_offset, length, ticks, reserved, expected_crc = struct.unpack_from(
            "<IIHHI", package, entry_offset)
        canonical_offset = payload_offset + index * FRAME_BYTES
        if frame_offset != canonical_offset:
            raise EepaError(f"frame {index} offset is not canonical")
        if length != FRAME_BYTES:
            raise EepaError(f"frame {index} length is not canonical")
        if ticks < MIN_FRAME_TICKS:
            raise EepaError(f"frame {index} duration is below 100 ticks")
        if reserved != 0:
            raise EepaError(f"frame {index} reserved bytes are nonzero")
        frame = package[frame_offset:frame_offset + length]
        if len(frame) != FRAME_BYTES:
            raise EepaError(f"frame {index} is truncated")
        actual_crc = crc32(frame)
        if actual_crc != expected_crc:
            raise EepaError(f"frame {index} CRC32 mismatch")
        duration_sum += ticks
        frames.append({
            "offset": frame_offset,
            "length": length,
            "duration_ticks": ticks,
            "crc32": f"{expected_crc:08x}",
        })
    if duration_sum != duration_ticks:
        raise EepaError("header duration does not equal directory sum")
    if duration_ticks > MAX_TICKS:
        raise EepaError("total duration exceeds 12000 ticks")

    return {
        "version": FORMAT_VERSION,
        "pixel_format": PIXEL_FORMAT,
        "width": WIDTH,
        "height": HEIGHT,
        "stride": STRIDE,
        "frame_count": frame_count,
        "frame_bytes": FRAME_BYTES,
        "duration_ticks": duration_ticks,
        "payload_offset": payload_offset,
        "total_length": total_length,
        "sha256": hashlib.sha256(package).hexdigest(),
        "frames": frames,
    }


def capabilities() -> bytes:
    value = bytearray(b"EEPC" + bytes((1, 3, 3, PIXEL_FORMAT)))
    value += struct.pack("<HHIHHIBBBB", WIDTH, HEIGHT, MAX_BYTES, MAX_FRAMES,
                         12, MAX_TICKS, 0, 0, FORMAT_VERSION, 0)
    return bytes(value) + struct.pack("<I", crc32(value))


def control(opcode: int, payload: bytes = b"",
            transfer_id: int = TRANSFER_ID) -> bytes:
    return (b"EEPW" + bytes((2, opcode)) +
            struct.pack("<HI", len(payload), transfer_id) + payload)


def begin(package: bytes, name: str,
          transfer_id: int = TRANSFER_ID) -> bytes:
    info = inspect_bytes(package)
    encoded_name = name.encode("utf-8")
    if len(encoded_name) > 63:
        raise EepaError("wallpaper name exceeds 63 UTF-8 bytes")
    payload = struct.pack(
        "<HHBBBBIHBxIBB2x", WIDTH, HEIGHT, PIXEL_FORMAT, 2,
        len(encoded_name), 0, len(package), info["frame_count"],
        FORMAT_VERSION, info["duration_ticks"], 0, 0)
    payload += hashlib.sha256(package).digest() + encoded_name
    return control(1, payload, transfer_id)


def data_frame(package: bytes, offset: int, chunk: bytes,
               transfer_id: int = TRANSFER_ID) -> bytes:
    del package
    payload = struct.pack("<IHHI", offset, len(chunk), 0, crc32(chunk)) + chunk
    return control(5, payload, transfer_id)


def trace_for(package: bytes, name: str, chunk_size: int = CHUNK_SIZE,
              transfer_id: int = TRANSFER_ID) -> dict:
    inspect_bytes(package)
    if not 1 <= chunk_size <= 65523 or not 0 <= transfer_id <= 0xFFFFFFFF:
        raise EepaError("trace chunk size or transfer ID is outside wire bounds")
    wire_frames = [
        ("Capabilities", capabilities()),
        ("QUERY", control(2, transfer_id=transfer_id)),
        ("BEGIN", begin(package, name, transfer_id)),
    ]
    for offset in range(0, len(package), chunk_size):
        chunk = package[offset:offset + chunk_size]
        wire_frames.append(("DATA", data_frame(package, offset, chunk,
                                                transfer_id)))
    wire_frames.extend((
        ("QUERY", control(2, transfer_id=transfer_id)),
        ("COMMIT", control(3, transfer_id=transfer_id)),
    ))
    return {
        "schema": "eepa-transfer-v2-trace-1",
        "transfer_id": transfer_id,
        "chunk_size": chunk_size,
        "name": name,
        "package_sha256": hashlib.sha256(package).hexdigest(),
        "package_base64": base64.b64encode(package).decode("ascii"),
        "frames": [
            {"order": order, "kind": kind, "hex": value.hex()}
            for order, (kind, value) in enumerate(wire_frames)
        ],
    }


def stable_json(value: dict) -> str:
    return json.dumps(value, indent=2, sort_keys=True) + "\n"


def command_build(args: argparse.Namespace) -> int:
    try:
        Path(args.output).write_bytes(build_fixture_bytes(
            args.variant, args.frame_duration, args.frame_count))
        return 0
    except (OSError, EepaError, struct.error, UnicodeError,
            ValueError) as error:
        print(f"EEPA_BUILD_ERROR: {error}", file=sys.stderr)
        return 1


def command_inspect(args: argparse.Namespace) -> int:
    try:
        info = inspect_bytes(Path(args.package).read_bytes())
    except (OSError, EepaError, struct.error, UnicodeError,
            ValueError) as error:
        print(f"EEPA_INSPECT_ERROR: {error}", file=sys.stderr)
        return 1
    summary_keys = (
        "version", "pixel_format", "width", "height", "stride",
        "frame_count", "frame_bytes", "duration_ticks", "payload_offset",
        "total_length", "sha256")
    print("EEPA_INSPECT_OK " + " ".join(
        f"{key}={info[key]}" for key in summary_keys))
    return 0


def command_make_trace(args: argparse.Namespace) -> int:
    try:
        trace = trace_for(Path(args.package).read_bytes(), args.name,
                          args.chunk_size, args.transfer_id)
        with Path(args.output).open("w", encoding="utf-8",
                                    newline="\n") as output:
            output.write(stable_json(trace))
    except (OSError, EepaError, struct.error, UnicodeError,
            ValueError) as error:
        print(f"EEPA_TRACE_ERROR: {error}", file=sys.stderr)
        return 1
    return 0


def command_verify_trace(args: argparse.Namespace) -> int:
    try:
        actual = json.loads(Path(args.trace).read_text(encoding="utf-8"))
        package = base64.b64decode(actual["package_base64"], validate=True)
        expected = trace_for(package, actual["name"], actual["chunk_size"],
                             actual["transfer_id"])
        if actual != expected:
            raise EepaError(
                "trace fields or frame bytes differ from recomputed v2 contract")
    except (OSError, KeyError, TypeError, ValueError, EepaError, struct.error,
            UnicodeError, binascii.Error) as error:
        print(f"EEPA_TRACE_ERROR: {error}", file=sys.stderr)
        return 1
    print(f"EEPA_TRACE_OK frames={len(actual['frames'])} "
          f"sha256={actual['package_sha256']}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    build = sub.add_parser("build-fixture")
    build.add_argument("--output", required=True)
    build.add_argument("--variant", choices=(
        "valid", "bad-header-crc", "bad-frame-crc", "thirteen-frames",
        "truncated-frame", "trailing-byte"), default="valid")
    build.add_argument("--frame-duration", type=int, default=100)
    build.add_argument("--frame-count", type=int, default=2)
    inspect = sub.add_parser("inspect")
    inspect.add_argument("package")
    trace = sub.add_parser("make-trace")
    trace.add_argument("--package", required=True)
    trace.add_argument("--output", required=True)
    trace.add_argument("--name", default=DEFAULT_NAME)
    trace.add_argument("--chunk-size", type=int, default=CHUNK_SIZE)
    trace.add_argument("--transfer-id", type=lambda value: int(value, 0),
                       default=TRANSFER_ID)
    verify = sub.add_parser("verify-trace")
    verify.add_argument("trace")
    args = parser.parse_args()
    return {
        "build-fixture": command_build,
        "inspect": command_inspect,
        "make-trace": command_make_trace,
        "verify-trace": command_verify_trace,
    }[args.command](args)


if __name__ == "__main__":
    raise SystemExit(main())

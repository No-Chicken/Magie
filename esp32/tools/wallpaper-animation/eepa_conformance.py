#!/usr/bin/env python3
"""Offline, standard-library conformance utility for the frozen EEPA/v2 wire contract."""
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

WIDTH = HEIGHT = 466
TILE = 16
TILES_X = TILES_Y = 30
TILE_COUNT = 900
FRAME_BYTES = WIDTH * HEIGHT * 2
MAX_BYTES = 5_242_880
MAX_FRAMES = 120
MAX_TICKS = 12_000
HEADER_BYTES = 64
DIRECTORY_BYTES = 20
TRANSFER_ID = 0x01020304
CHUNK_SIZE = 192
DEFAULT_NAME = "Blink"


class EepaError(ValueError):
    pass


def crc32(data: bytes) -> int:
    """CRC-32/ISO-HDLC: reflected polynomial, init/final xor 0xffffffff."""
    return zlib.crc32(data) & 0xFFFFFFFF


def u16(data: bytes, offset: int) -> int:
    return struct.unpack_from("<H", data, offset)[0]


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def tile_pixels(index: int) -> tuple[int, int, int]:
    if not 0 <= index < TILE_COUNT:
        raise EepaError("tile index out of range")
    x, y = index % TILES_X, index // TILES_X
    width = 2 if x == TILES_X - 1 else TILE
    height = 2 if y == TILES_Y - 1 else TILE
    return width, height, width * height


def encode_packbits(pixels: bytes) -> bytes:
    """Canonical RGB565 PackBits: repeat every run >=2, literals otherwise.

    Both forms are capped at 128 pixels; a literal is maximal until the next
    repeat run.  Pixels are already two-byte little-endian RGB565 values.
    """
    if len(pixels) % 2:
        raise EepaError("odd RGB565 input")
    values = [pixels[i:i + 2] for i in range(0, len(pixels), 2)]
    output = bytearray()
    i = 0
    while i < len(values):
        run = 1
        while i + run < len(values) and values[i + run] == values[i] and run < 128:
            run += 1
        if run >= 2:
            output.append(0x80 | (run - 1))
            output.extend(values[i])
            i += run
            continue
        start = i
        i += 1
        while i < len(values) and i - start < 128:
            next_run = 1
            while i + next_run < len(values) and values[i + next_run] == values[i] and next_run < 128:
                next_run += 1
            if next_run >= 2:
                break
            i += 1
        literal = values[start:i]
        output.append(len(literal) - 1)
        output.extend(b"".join(literal))
    return bytes(output)


def tile_record(index: int, pixel: bytes) -> bytes:
    _, _, count = tile_pixels(index)
    encoded = encode_packbits(pixel * count)
    return struct.pack("<HBBHH", index, 1, 0, count, len(encoded)) + encoded


def build_fixture_bytes(variant: str = "valid", frame_duration: int = 100) -> bytes:
    """Build the canonical two-frame fixture without filesystem or product code."""
    frame0 = b"\x00\x00" * (WIDTH * HEIGHT)
    frame1 = bytearray(frame0)
    # Tile 0 is a solid RGB565 red (0xf800 encoded little endian).
    for y in range(TILE):
        row = y * WIDTH * 2
        for x in range(TILE):
            frame1[row + x * 2:row + x * 2 + 2] = b"\x00\xf8"
    record0 = b"".join(tile_record(index, b"\x00\x00") for index in range(TILE_COUNT))
    record1 = tile_record(0, b"\x00\xf8")
    payload_offset = HEADER_BYTES + 2 * DIRECTORY_BYTES
    record1_offset = (payload_offset + len(record0) + 3) & ~3
    padding = b"\x00" * (record1_offset - payload_offset - len(record0))
    total = record1_offset + len(record1)
    header = bytearray(HEADER_BYTES)
    header[0:4] = b"EEPA"
    header[4:8] = bytes((1, 1, TILE, TILE))
    if not 100 <= frame_duration <= MAX_TICKS // 2:
        raise EepaError("fixture frame duration is outside frozen bounds")
    struct.pack_into("<HHHHIIII", header, 8, WIDTH, HEIGHT, 2, DIRECTORY_BYTES,
                     frame_duration * 2, HEADER_BYTES, payload_offset, total)
    struct.pack_into("<I", header, 32, 0)
    struct.pack_into("<I", header, 36, crc32(header[:36]))
    directory = bytearray(2 * DIRECTORY_BYTES)
    struct.pack_into("<IIHHHHI", directory, 0, payload_offset, len(record0), frame_duration,
                     1, TILE_COUNT, 0, crc32(frame0))
    struct.pack_into("<IIHHHHI", directory, DIRECTORY_BYTES, record1_offset,
                     len(record1), frame_duration, 0, 1, 0, crc32(frame1))
    package = bytearray(header + directory + record0 + padding + record1)
    if variant == "bad-frame-crc":
        # Directory integrity is intentionally not header-covered; the outer
        # package remains parseable and reaches decoded-frame CRC validation.
        package[HEADER_BYTES + DIRECTORY_BYTES + 16] ^= 1
    elif variant == "bad-rle":
        # First tile remains structurally present but its first PackBits token
        # becomes a 128-pixel literal with only five bytes available.
        package[payload_offset + 8] = 0x7F
    elif variant == "bad-frame0-padding":
        package[payload_offset:payload_offset] = b"\x00\x00\x00\x00"
        struct.pack_into("<I", package, 28, total + 4)
        struct.pack_into("<I", package, HEADER_BYTES, payload_offset + 4)
        struct.pack_into("<I", package, HEADER_BYTES + DIRECTORY_BYTES, record1_offset + 4)
        struct.pack_into("<I", package, 36, crc32(package[:36]))
    elif variant == "truncated-directory":
        package = package[:100]
        struct.pack_into("<I", package, 28, len(package))
        struct.pack_into("<I", package, 36, crc32(package[:36]))
    elif variant == "truncated-tile":
        old_end = payload_offset + len(record0)
        del package[old_end - 4:old_end]
        struct.pack_into("<I", package, HEADER_BYTES + 4, len(record0) - 4)
        struct.pack_into("<I", package, HEADER_BYTES + DIRECTORY_BYTES, record1_offset - 4)
        struct.pack_into("<I", package, 28, total - 4)
        struct.pack_into("<I", package, 36, crc32(package[:36]))
    elif variant != "valid":
        raise EepaError("unknown fixture variant")
    return bytes(package)


def decode_rle(encoded: bytes, expected_pixels: int, label: str) -> bytes:
    out = bytearray()
    cursor = 0
    while cursor < len(encoded):
        control = encoded[cursor]
        cursor += 1
        count = (control & 0x7F) + 1
        repeat = bool(control & 0x80)
        needed = 2 if repeat else count * 2
        if cursor + needed > len(encoded):
            raise EepaError(f"{label}: PackBits input truncated")
        if len(out) // 2 + count > expected_pixels:
            raise EepaError(f"{label}: PackBits output overruns tile")
        if repeat:
            out.extend(encoded[cursor:cursor + 2] * count)
        else:
            out.extend(encoded[cursor:cursor + needed])
        cursor += needed
    if cursor != len(encoded) or len(out) != expected_pixels * 2:
        raise EepaError(f"{label}: PackBits output does not exactly fill tile")
    if encode_packbits(bytes(out)) != encoded:
        raise EepaError(f"{label}: PackBits tokenization is noncanonical")
    return bytes(out)


def write_tile(frame: bytearray, index: int, pixels: bytes) -> None:
    tw, th, count = tile_pixels(index)
    if len(pixels) != count * 2:
        raise EepaError("decoded tile has incorrect pixel count")
    tx, ty = index % TILES_X, index // TILES_X
    for y in range(th):
        destination = ((ty * TILE + y) * WIDTH + tx * TILE) * 2
        source = y * tw * 2
        frame[destination:destination + tw * 2] = pixels[source:source + tw * 2]


def inspect_bytes(package: bytes) -> dict:
    if len(package) < HEADER_BYTES:
        raise EepaError("package shorter than 64-byte header")
    if len(package) > MAX_BYTES:
        raise EepaError("package exceeds 5242880-byte limit")
    if package[:4] != b"EEPA":
        raise EepaError("bad magic")
    if package[4:8] != bytes((1, 1, TILE, TILE)):
        raise EepaError("unsupported version, pixel format, or tile size")
    width, height, frames, directory_size = struct.unpack_from("<HHHH", package, 8)
    duration, directory_offset, payload_offset, total_length, flags, header_crc = struct.unpack_from("<IIIIII", package, 16)
    if (width, height, directory_size, directory_offset, flags) != (WIDTH, HEIGHT, DIRECTORY_BYTES, HEADER_BYTES, 0):
        raise EepaError("header fields are not canonical")
    if any(package[40:64]):
        raise EepaError("header reserved bytes are nonzero")
    if crc32(package[:36]) != header_crc:
        raise EepaError("header CRC32 mismatch")
    if not 2 <= frames <= MAX_FRAMES or duration > MAX_TICKS:
        raise EepaError("frame or duration limit exceeded")
    if len(package) < HEADER_BYTES + frames * DIRECTORY_BYTES:
        raise EepaError("directory entry is truncated")
    if payload_offset != HEADER_BYTES + frames * DIRECTORY_BYTES or total_length != len(package):
        raise EepaError("directory bounds or total length is invalid")
    if payload_offset >= total_length:
        raise EepaError("empty payload is invalid")
    entries = []
    duration_total = 0
    previous_end = payload_offset
    for frame_index in range(frames):
        offset = HEADER_BYTES + frame_index * DIRECTORY_BYTES
        record_offset, record_length, ticks, flags, changed, reserved, decoded_crc = struct.unpack_from("<IIHHHHI", package, offset)
        if reserved:
            raise EepaError(f"frame {frame_index}: directory reserved bytes are nonzero")
        if record_offset % 4 or not record_length or record_offset < payload_offset or record_offset + record_length > total_length:
            raise EepaError(f"frame {frame_index}: record extent is invalid")
        if frame_index == 0 and record_offset != payload_offset:
            raise EepaError("frame 0: first record must begin at payload offset")
        if record_offset < previous_end or (frame_index and record_offset - previous_end > 3):
            raise EepaError(f"frame {frame_index}: records are unsorted, overlap, or have invalid alignment")
        if any(package[previous_end:record_offset]):
            raise EepaError(f"frame {frame_index}: alignment padding is nonzero")
        if ticks < 100 or (frame_index == 0 and (flags != 1 or changed != TILE_COUNT)) or (frame_index and (flags != 0 or not 1 <= changed <= TILE_COUNT)):
            raise EepaError(f"frame {frame_index}: flags, duration, or changed-tile count is invalid")
        duration_total += ticks
        entries.append((record_offset, record_length, changed, decoded_crc))
        previous_end = record_offset + record_length
    if previous_end != total_length or duration_total != duration:
        raise EepaError("directory does not exactly cover payload or duration total")
    frame = bytearray(FRAME_BYTES)
    for frame_index, (record_offset, record_length, changed, decoded_crc) in enumerate(entries):
        cursor, end, previous_tile = record_offset, record_offset + record_length, -1
        for _ in range(changed):
            if cursor + 8 > end:
                raise EepaError(f"frame {frame_index}: tile record is truncated")
            index, codec, reserved, pixels, encoded_length = struct.unpack_from("<HBBHH", package, cursor)
            cursor += 8
            if index <= previous_tile or codec != 1 or reserved or cursor + encoded_length > end or not encoded_length:
                raise EepaError(f"frame {frame_index}: tile ordering, header, or extent is invalid")
            _, _, expected_pixels = tile_pixels(index)
            if pixels != expected_pixels:
                raise EepaError(f"frame {frame_index}: edge tile pixel count is invalid")
            decoded = decode_rle(package[cursor:cursor + encoded_length], pixels, f"frame {frame_index} tile {index}")
            write_tile(frame, index, decoded)
            cursor += encoded_length
            previous_tile = index
        if cursor != end:
            raise EepaError(f"frame {frame_index}: tile records do not exactly consume frame record")
        if crc32(frame) != decoded_crc:
            raise EepaError(f"frame {frame_index}: decoded frame CRC32 mismatch")
    return {"bytes": len(package), "frames": frames, "duration_ticks": duration,
            "sha256": hashlib.sha256(package).hexdigest()}


def capabilities() -> bytes:
    value = bytearray(b"EEPC" + bytes((1, 3, 3, 1)))
    value += struct.pack("<HHIHHIBBBB", WIDTH, HEIGHT, MAX_BYTES, MAX_FRAMES, 12,
                         MAX_TICKS, TILE, TILE, 1, 0)
    return bytes(value) + struct.pack("<I", crc32(value))


def control(opcode: int, payload: bytes = b"", transfer_id: int = TRANSFER_ID) -> bytes:
    return b"EEPW" + bytes((2, opcode)) + struct.pack("<HI", len(payload), transfer_id) + payload


def begin(package: bytes, name: str, transfer_id: int = TRANSFER_ID) -> bytes:
    info = inspect_bytes(package)
    encoded_name = name.encode("utf-8")
    if len(encoded_name) > 63:
        raise EepaError("wallpaper name exceeds 63 UTF-8 bytes")
    payload = struct.pack("<HHBBBBIHBxIBB2x", WIDTH, HEIGHT, 1, 2, len(encoded_name), 0,
                          len(package), info["frames"], 1, info["duration_ticks"], TILE, TILE)
    payload += hashlib.sha256(package).digest() + encoded_name
    return control(1, payload, transfer_id)


def data_frame(package: bytes, offset: int, chunk: bytes, transfer_id: int = TRANSFER_ID) -> bytes:
    payload = struct.pack("<IHHI", offset, len(chunk), 0, crc32(chunk)) + chunk
    return control(5, payload, transfer_id)


def trace_for(package: bytes, name: str, chunk_size: int = CHUNK_SIZE,
              transfer_id: int = TRANSFER_ID) -> dict:
    inspect_bytes(package)
    if not 1 <= chunk_size <= 65523 or not 0 <= transfer_id <= 0xFFFFFFFF:
        raise EepaError("trace chunk size or transfer ID is outside wire bounds")
    frames = [("Capabilities", capabilities()), ("QUERY", control(2, transfer_id=transfer_id)), ("BEGIN", begin(package, name, transfer_id))]
    for offset in range(0, len(package), chunk_size):
        frames.append(("DATA", data_frame(package, offset, package[offset:offset + chunk_size], transfer_id)))
    frames.extend((("QUERY", control(2, transfer_id=transfer_id)), ("COMMIT", control(3, transfer_id=transfer_id))))
    return {
        "schema": "eepa-transfer-v2-trace-1",
        "transfer_id": transfer_id,
        "chunk_size": chunk_size,
        "name": name,
        "package_sha256": hashlib.sha256(package).hexdigest(),
        "package_base64": base64.b64encode(package).decode("ascii"),
        "frames": [{"order": order, "kind": kind, "hex": value.hex()} for order, (kind, value) in enumerate(frames)],
    }


def stable_json(value: dict) -> str:
    return json.dumps(value, indent=2, sort_keys=True) + "\n"


def command_build(args: argparse.Namespace) -> int:
    try:
        Path(args.output).write_bytes(build_fixture_bytes(args.variant,
                                                           args.frame_duration))
        return 0
    except (OSError, EepaError, struct.error, UnicodeError, ValueError) as error:
        print(f"EEPA_BUILD_ERROR: {error}", file=sys.stderr)
        return 1


def command_inspect(args: argparse.Namespace) -> int:
    try:
        info = inspect_bytes(Path(args.package).read_bytes())
    except (OSError, EepaError, struct.error, UnicodeError, ValueError) as error:
        print(f"EEPA_INSPECT_ERROR: {error}", file=sys.stderr)
        return 1
    print("EEPA_INSPECT_OK " + " ".join(f"{key}={value}" for key, value in sorted(info.items())))
    return 0


def command_make_trace(args: argparse.Namespace) -> int:
    try:
        trace = trace_for(Path(args.package).read_bytes(), args.name,
                          args.chunk_size, args.transfer_id)
        Path(args.output).write_text(stable_json(trace), encoding="utf-8", newline="\n")
    except (OSError, EepaError, struct.error, UnicodeError, ValueError) as error:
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
            raise EepaError("trace fields or frame bytes differ from recomputed v2 contract")
    except (OSError, KeyError, TypeError, ValueError, EepaError, struct.error,
            UnicodeError, binascii.Error) as error:
        print(f"EEPA_TRACE_ERROR: {error}", file=sys.stderr)
        return 1
    print(f"EEPA_TRACE_OK frames={len(actual['frames'])} sha256={actual['package_sha256']}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    build = sub.add_parser("build-fixture")
    build.add_argument("--output", required=True)
    build.add_argument("--variant", choices=("valid", "bad-frame-crc", "bad-rle", "bad-frame0-padding", "truncated-directory", "truncated-tile"), default="valid")
    build.add_argument("--frame-duration", type=int, default=100)
    inspect = sub.add_parser("inspect")
    inspect.add_argument("package")
    trace = sub.add_parser("make-trace")
    trace.add_argument("--package", required=True)
    trace.add_argument("--output", required=True)
    trace.add_argument("--name", default=DEFAULT_NAME)
    trace.add_argument("--chunk-size", type=int, default=CHUNK_SIZE)
    trace.add_argument("--transfer-id", type=lambda value: int(value, 0), default=TRANSFER_ID)
    verify = sub.add_parser("verify-trace")
    verify.add_argument("trace")
    args = parser.parse_args()
    return {"build-fixture": command_build, "inspect": command_inspect,
            "make-trace": command_make_trace,
            "verify-trace": command_verify_trace}[args.command](args)


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""Inspect an old-layout 16 MiB backup; optionally export original TinyRT v1 packages.

Only local files are read. No serial/BLE, flash commands, replacement flash images,
signature authentication, Wasm execution, asset decoding or NVS migration occurs.
Invalid/ambiguous metadata fails closed. Export requires a new directory.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import zlib

FLASH_SIZE = 0x1000000
ASSET_BASE = 0x610000
OLD_ASSET_SIZE = 0x900000
NEW_ASSET_SIZE = 0x500000
OLD_PACKAGE_BASE = 0xF10000
OLD_PACKAGE_SIZE = 0xE0000
OLD_SLOT_SIZE = 0x4A000
NEW_PACKAGE_BASE = 0xB10000
DATA_BASE = 0xFF0000
SECTOR = 4096
OLD_LAYOUT = [
    ("nvs", 1, 2, 0x9000, 0x4000),
    ("otadata", 1, 0, 0xD000, 0x2000),
    ("phy_init", 1, 1, 0xF000, 0x1000),
    ("ota_0", 0, 0x10, 0x10000, 0x300000),
    ("ota_1", 0, 0x11, 0x310000, 0x300000),
    ("storage", 1, 0x82, ASSET_BASE, OLD_ASSET_SIZE),
]
OLD_APP_LAYOUT = [
    ("app_packages", 1, 6, OLD_PACKAGE_BASE, OLD_PACKAGE_SIZE),
    ("app_data", 1, 2, DATA_BASE, 0x10000),
]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def erased(data):
    return data.count(255) == len(data)


def canonical_string(raw, encoding, label):
    end = raw.find(b"\0")
    require(end > 0 and not any(raw[end:]), f"invalid {label} padding")
    try:
        return raw[:end].decode(encoding)
    except UnicodeError as exc:
        raise ValueError(f"invalid {label} encoding") from exc


def app_id(raw):
    value = canonical_string(raw, "ascii", "app ID")
    require(re.fullmatch(r"[a-z0-9._-]{1,31}", value), "invalid app ID characters")
    return value


def inspect_partitions(data):
    table = data[0x8000:0x9000]
    rows = []
    digest_at = None
    for offset in range(0, 0xC00, 32):
        record = table[offset:offset + 32]
        if record[:2] == b"\xeb\xeb":
            require(record[2:16] == b"\xff" * 14, "invalid partition MD5 marker")
            require(record[16:] == hashlib.md5(table[:offset]).digest(), "partition MD5 mismatch")
            digest_at = offset
            break
        require(record[:2] == b"\xaa\x50", "missing partition magic/MD5 or unknown partition table")
        _, kind, subtype, address, size, label, flags = struct.unpack("<HBBII16sI", record)
        require(flags == 0, "encrypted/readonly partition flags are unsupported")
        rows.append((canonical_string(label, "ascii", "partition label"), kind, subtype, address, size))
    require(digest_at is not None, "partition MD5 record is missing")
    require(erased(table[digest_at + 32:]), "partition table has non-erased trailing data")
    require(rows == OLD_LAYOUT or rows == OLD_LAYOUT + OLD_APP_LAYOUT,
            "unsupported partition layout: expected original 9 MiB storage and unchanged OTA slots")
    return [{"label": row[0], "type": row[1], "subtype": row[2],
             "address": row[3], "size": row[4]} for row in rows]


def inspect_assets(data):
    table = data[ASSET_BASE:ASSET_BASE + 1024]
    slots = []
    if not erased(table):
        magic, version, count, reserved = struct.unpack_from("<4sHHI", table)
        require(magic == b"EEAS" and version == 1 and 1 <= count <= 16 and reserved == 0,
                "unrecognized or incomplete EEAS asset directory")
        for index in range(count):
            offset, size, kind, flags, name, pad = struct.unpack_from("<IIBB48sH", table, 12 + 60 * index)
            require(offset >= 1024 and offset % 64 == 0 and size > 0
                    and offset < OLD_ASSET_SIZE and size <= OLD_ASSET_SIZE - offset,
                    f"asset {index} is outside the old storage partition or misaligned")
            require(kind in (1, 2) and flags == 0 and pad == 0, f"asset {index} has unknown flags/kind")
            # Device names may have a truncated final UTF-8 character. Names are
            # descriptive only; never used as filenames or migration authority.
            require(b"\0" in name, f"asset {index} name is not terminated")
            slots.append({"index": index, "offset": offset, "length": size,
                          "end": offset + size, "kind": kind,
                          "name": name.split(b"\0", 1)[0].decode("utf-8", errors="replace")})
        ordered = sorted(slots, key=lambda row: row["offset"])
        require(all(a["end"] <= b["offset"] for a, b in zip(ordered, ordered[1:])),
                "overlapping EEAS asset extents")
    outside = [row["index"] for row in slots if row["end"] > NEW_ASSET_SIZE]
    return {"count": len(slots), "slots": slots, "fits_5_mib": not outside,
            "outside_new_partition": outside,
            "highest_end": max((row["end"] for row in slots), default=1024),
            "payload_bytes": sum(row["length"] for row in slots),
            "payloads_decoded": False}


def decode_directory(raw):
    if erased(raw):
        return None
    magic, version, count, generation, reserved = struct.unpack_from("<8sIIQ8s", raw)
    require(magic == b"TRDIR001" and version == 1 and count <= 2 and generation > 0
            and reserved == b"\0" * 8, "unknown or malformed old TinyRT directory")
    crc, committed = struct.unpack_from("<II", raw, 4088)
    require(committed == 0 and crc == zlib.crc32(raw[:4088]), "old TinyRT directory CRC/commit mismatch")
    require(erased(raw[32 + count * 80:4088]), "old TinyRT directory has unknown trailing records")
    records = []
    for index in range(count):
        identity, app_version, slot, length, digest, pad = struct.unpack_from("<32sIII32sI", raw, 32 + index * 80)
        identity = app_id(identity)
        require(app_version > 0 and slot < 3 and 256 < length <= OLD_SLOT_SIZE and pad == 0,
                "invalid old TinyRT package slot/length/version")
        require(all(row["app_id"] != identity and row["slot"] != slot for row in records),
                "duplicate old TinyRT package ID/slot")
        records.append({"app_id": identity, "version": app_version, "slot": slot,
                        "package_size": length, "sha256": digest.hex()})
    return {"generation": generation, "packages": records}


def validate_package(blob, record):
    require(hashlib.sha256(blob).hexdigest() == record["sha256"], "old package whole-file SHA-256 mismatch")
    magic, fmt, header_size = struct.unpack_from("<8sHH", blob)
    fields = struct.unpack_from("<11I", blob, 12)
    total, wasm_offset, wasm_size, asset_offset, asset_size, version, abi, permissions, pages, budget, _key = fields
    require(magic == b"TRPKG001" and fmt == 1 and header_size == 256 and total == len(blob),
            "invalid old package header or total size")
    require(wasm_offset == 256 and wasm_size > 8 and wasm_size <= total - 256
            and asset_offset == 256 + wasm_size and asset_size == total - asset_offset,
            "invalid old package payload ranges")
    require(version == record["version"] and app_id(blob[56:88]) == record["app_id"],
            "old package identity does not match directory")
    require(abi == 1 and permissions <= 15 and 1 <= pages <= 16 and 1 <= budget <= 100000,
            "unsupported old package ABI/policy")
    canonical_string(blob[88:152], "utf-8", "package title")
    require(blob[184:192] == b"\0" * 8 and blob[256:264] == b"\0asm\1\0\0\0",
            "invalid old package reserved bytes/Wasm header")
    require(hashlib.sha256(blob[256:]).digest() == blob[152:184], "old package payload SHA-256 mismatch")
    # This is an integrity-preserving export, not trust verification. The new
    # host must authenticate the original signature and validate the Wasm ABI.


def inspect_packages(data):
    region = data[OLD_PACKAGE_BASE:DATA_BASE]
    directories = [decode_directory(region[i * SECTOR:(i + 1) * SECTOR]) for i in range(2)]
    valid = [value for value in directories if value is not None]
    if not valid:
        require(erased(region), "old package area contains data without a committed directory")
        return {"count": 0, "generation": None, "packages": []}, []
    if len(valid) == 2 and valid[0]["generation"] == valid[1]["generation"]:
        require(valid[0] == valid[1], "ambiguous old directory generation")
    selected = max(valid, key=lambda value: value["generation"])
    blobs = []
    for record in selected["packages"]:
        start = 0x2000 + record["slot"] * OLD_SLOT_SIZE
        blob = region[start:start + record["package_size"]]
        validate_package(blob, record)
        record["signature_verified"] = False
        record["wasm_validated"] = False
        # A fixed prefix plus the full digest avoids Windows device names and
        # path traversal even for IDs such as 'con' or '..'. ID is only metadata.
        record["export_file"] = f"app-{record['sha256']}.trpkg"
        blobs.append(blob)
    return {"count": len(blobs), **selected}, blobs


def inspect_backup(path, export_dir=None):
    path = Path(path)
    require(path.is_file() and path.stat().st_size == FLASH_SIZE,
            "backup must be one complete 16 MiB file")
    with path.open("rb") as stream:
        data = stream.read(FLASH_SIZE + 1)
    require(len(data) == FLASH_SIZE, "backup size changed while reading")
    partitions = inspect_partitions(data)
    assets = inspect_assets(data)
    packages, blobs = inspect_packages(data)
    report = {"backup": str(path.resolve()), "backup_sha256": hashlib.sha256(data).hexdigest(),
              "device_access": False, "layout": "original-9-mib-assets",
              "partitions": partitions, "assets": assets, "old_packages": packages,
              "new_package_region_erased": erased(data[NEW_PACKAGE_BASE:DATA_BASE]),
              "app_data_erased": erased(data[DATA_BASE:]),
              "app_data_migrated": False}
    if export_dir is not None:
        destination = Path(export_dir)
        require(not destination.exists(), "package export directory must not already exist")
        destination.mkdir(parents=True, exist_ok=False)
        # All metadata and every selected package were checked before any output.
        for record, blob in zip(packages["packages"], blobs):
            with (destination / record["export_file"]).open("xb") as stream:
                stream.write(blob)
        report["export_directory"] = str(destination.resolve())
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backup", type=Path, help="existing complete 16 MiB flash backup")
    parser.add_argument("--export-packages", type=Path, metavar="NEW_DIRECTORY",
                        help="export intact committed v1 packages; directory must not exist")
    args = parser.parse_args(argv)
    try:
        report = inspect_backup(args.backup, args.export_packages)
    except (OSError, ValueError) as exc:
        print(f"Migration inspection refused: {exc}", file=sys.stderr)
        return 1
    print(json.dumps(report, ensure_ascii=True, indent=2))
    return 0 if report["assets"]["fits_5_mib"] else 2


if __name__ == "__main__":
    sys.exit(main())

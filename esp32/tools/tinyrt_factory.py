#!/usr/bin/env python3
"""Create a clean ESP32-S3 16 MiB developer-kit image from one IDF build.

Local files only. No serial, BLE, flashing, device backup, private key, NVS data
or preinstalled package input. Output is a new directory; overwriting is refused.
Image checksums/digests and signature-block framing do not authenticate a signer.
Keep the sibling trust/profile generators alongside this tool. AOT verification
also reads the public provenance inputs recorded in the build's CMake cache.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import struct
import sys
import zlib

FLASH_SIZE = 0x1000000
LAYOUT = [
    ("nvs", 1, 2, 0x9000, 0x4000), ("otadata", 1, 0, 0xD000, 0x2000),
    ("phy_init", 1, 1, 0xF000, 0x1000), ("ota_0", 0, 0x10, 0x10000, 0x300000),
    ("ota_1", 0, 0x11, 0x310000, 0x300000), ("storage", 1, 0x82, 0x610000, 0x500000),
    ("app_packages", 1, 6, 0xB10000, 0x4E0000), ("app_data", 1, 2, 0xFF0000, 0x10000),
]
FILES = [
    ("bootloader", 0, "bootloader/bootloader.bin", 0x8000),
    ("partition-table", 0x8000, "partition_table/partition-table.bin", 4096),
    ("otadata", 0xD000, "ota_data_initial.bin", 8192),
    ("app", 0x10000, "eebadge.bin", 0x300000),
]
# This is public demonstration material (P-256 generator point), never a secret.
DEVELOPMENT_PUBLIC = bytes.fromhex(
    "046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
    "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")
RUNTIME_PATCHES = ("0001-exec-env-cancellation.patch", "0002-aot-dbus-writes.patch",
                   "0003-aot-mapping-budget.patch", "0004-esp-idf-native-stack.patch")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, f"duplicate JSON key: {key}")
        result[key] = value
    return result


def read_input(build, name, maximum=0x400000):
    path = (build / name).resolve()
    require(path.is_relative_to(build), f"build input escapes build directory: {name}")
    require(path.is_file() and 0 < path.stat().st_size <= maximum, f"invalid input size: {name}")
    data = path.read_bytes()
    require(len(data) <= maximum, f"input grew while reading: {name}")
    return data


def json_input(raw):
    value = json.loads(raw, object_pairs_hook=unique_object)
    require(isinstance(value, dict), "JSON input must be an object")
    return value


def generator_module(name):
    # Only repository-owned sibling generators are loaded, never build inputs.
    spec = importlib.util.spec_from_file_location(name, Path(__file__).with_name(name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def verify_table(raw):
    require(len(raw) in (3072, 4096), "unexpected partition table length")
    expected = b"".join(struct.pack("<HBBII16sI", 0x50AA, kind, sub, address, size, label.encode(), 0)
                        for label, kind, sub, address, size in LAYOUT)
    require(raw[:len(expected)] == expected, "partition layout must be the exact eight-partition 5 MiB asset layout")
    marker = raw[len(expected):len(expected) + 32]
    require(marker[:16] == b"\xeb\xeb" + b"\xff" * 14 and marker[16:] == hashlib.md5(expected).digest(),
            "partition MD5 marker/digest mismatch")
    require(all(byte == 255 for byte in raw[len(expected) + 32:]), "partition table has unexpected trailing data")


def verify_image(raw, label):
    require(len(raw) >= 24 and raw[0] == 0xE9 and 1 <= raw[1] <= 16,
            f"invalid {label} firmware image header")
    require(struct.unpack_from("<H", raw, 12)[0] == 9 and raw[2:4] == b"\x02\x4f" and raw[23] == 1,
            f"{label} image must be ESP32-S3 / DIO / 80 MHz / 16 MiB with appended SHA-256")
    position, checksum = 24, 0xEF
    for _ in range(raw[1]):
        require(position + 8 <= len(raw), f"truncated {label} image segment")
        size = struct.unpack_from("<I", raw, position + 4)[0]
        position += 8
        require(size <= len(raw) - position, f"invalid {label} image segment size")
        for byte in raw[position:position + size]:
            checksum ^= byte
        position += size
    checksum_at = position + 15 - position % 16
    end = checksum_at + 33
    require(end <= len(raw) and raw[checksum_at] == checksum, f"{label} image checksum mismatch")
    require(hashlib.sha256(raw[:checksum_at + 1]).digest() == raw[checksum_at + 1:end],
            f"{label} image SHA-256 mismatch")
    if end == len(raw):
        return 0
    # IDF may append Secure Boot v2 RSA framing for signed OTA without eFuses.
    # Check its CRC/content digest, but make no signer-authentication claim.
    signed_end = (end + 4095) // 4096 * 4096
    require(len(raw) == signed_end + 4096 and all(byte == 255 for byte in raw[end:signed_end]),
            f"unexpected {label} image trailer")
    sector, count = raw[signed_end:], 0
    for index in range(3):
        block = sector[index * 1216:(index + 1) * 1216]
        if block == b"\xff" * 1216:
            break
        require(block[:4] == b"\xe7\x02\0\0" and block[4:36] == hashlib.sha256(raw[:signed_end]).digest()
                and struct.unpack_from("<I", block, 1196)[0] == zlib.crc32(block[:1196])
                and block[1200:] == b"\0" * 16, f"invalid {label} signature block framing/digest/CRC")
        count += 1
    require(count and all(byte == 255 for byte in sector[count * 1216:]), f"invalid {label} signature sector")
    return count


def verify_configuration(config, cache, trust):
    require(config.get("TINYRT_TEST_CONSOLE") is False, "test console must explicitly be disabled in build config")
    require(config.get("TINYRT_PERFORMANCE") is False, "performance instrumentation must explicitly be disabled")
    require(type(config.get("TINYRT_AOT")) is bool, "AOT configuration must explicitly be enabled or disabled")
    cache_values = {}
    for key, value in re.findall(r"^([^/#\r\n:]+):[^=\r\n]+=(.*)$", cache, re.MULTILINE):
        require(key not in cache_values, f"duplicate CMake cache key: {key}")
        cache_values[key] = value.rstrip("\r")
    require(cache_values.get("TINYRT_ALLOW_DEVELOPMENT_KEY") == "ON", "development-key CMake opt-in must be ON")
    require(config.get("IDF_TARGET") == cache_values.get("IDF_TARGET") == "esp32s3", "build must target ESP32-S3")
    require(cache_values.get("CMAKE_PROJECT_NAME") == "eebadge", "build must belong to eebadge")
    require(config.get("ESPTOOLPY_FLASHSIZE") == "16MB", "build must configure 16 MiB Flash")
    require(config.get("PARTITION_TABLE_CUSTOM") is True and config.get("PARTITION_TABLE_MD5") is True
            and config.get("PARTITION_TABLE_OFFSET") == 0x8000, "invalid partition table configuration")
    require(config.get("SECURE_BOOT") is False and config.get("SECURE_FLASH_ENC_ENABLED") is False,
            "encrypted Flash or eFuse Secure Boot build is not a plain developer-kit image")
    require(type(config.get("SECURE_BOOT_BUILD_SIGNED_BINARIES")) is bool, "missing app signature build configuration")
    authority = "development" if config["TINYRT_AOT"] else "none"
    expected = generator_module("generate_tinyrt_trust").header_for([(1, "demo.", DEVELOPMENT_PUBLIC, authority)])
    require(trust.replace("\r\n", "\n") == expected,
            "generated trust must contain only development key 1 scoped to demo. with " + authority + " AOT authority")
    return cache_values, authority


def verify_aot_profile(config, cache, raw):
    generator = generator_module("generate_tinyrt_profile")
    value, release = None, None
    if config["TINYRT_AOT"]:
        require(config.get("SPIRAM") is True, "AOT developer image requires PSRAM")
        paths = {}
        for name in ("TINYRT_ROOT", "TINYRT_AOT_PROVENANCE", "TINYRT_AOT_RELEASE_PROFILE"):
            text = cache.get(name)
            require(isinstance(text, str) and text and Path(text).is_absolute(),
                    "AOT requires an absolute CMake path: " + name)
            paths[name] = Path(text).resolve()
        release_raw = paths["TINYRT_AOT_RELEASE_PROFILE"].read_bytes()
        release = json_input(release_raw)
        require(release.get("development") is True and release.get("signing_key_id") == 1
                and release.get("signing_key_sha256") == hashlib.sha256(DEVELOPMENT_PUBLIC).hexdigest(),
                "AOT release profile must use development signing key 1 (PUBLIC demonstration key)")
        value, _ = generator.load_profile(enable_aot=True,
            source_lock=paths["TINYRT_ROOT"] / "tools/toolchain/source-lock.json",
            provenance=paths["TINYRT_AOT_PROVENANCE"], release_profile=paths["TINYRT_AOT_RELEASE_PROFILE"],
            runtime_patches=[paths["TINYRT_ROOT"] / "patches/wamr" / name for name in RUNTIME_PATCHES],
            target_arch="xtensa", target_cpu="esp32s3")
        require(paths["TINYRT_AOT_RELEASE_PROFILE"].read_bytes() == release_raw, "AOT release profile changed during verification")
    require(raw.decode("utf-8").replace("\r\n", "\n") == generator.header_for(value),
            "generated AOT profile must exactly match the verified build configuration")
    aot = {"enabled": value is not None}
    if value is not None:
        aot.update(value)
        aot.update(runtime_abi_revision=1, safety_flags=7, activation_requires_platform_and_guard=True,
                   provenance_sha256=release["provenance_sha256"],
                   release_profile_sha256=hashlib.sha256(release_raw).hexdigest())
    return {"package_formats": [1], "backends": ["wasm", "aot"] if value is not None else ["wasm"], "aot": aot}


def build_factory(flasher_args, output_dir, *, development_key_ack=False):
    require(development_key_ack, "explicit development-key acknowledgment is required")
    flasher_args = Path(flasher_args).resolve()
    require(flasher_args.name == "flasher_args.json", "input must be build/flasher_args.json")
    build, output = flasher_args.parent, Path(output_dir)
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"output directory already exists: {output}")
    evidence = {name: read_input(build, name) for name in
                ("flasher_args.json", "config/sdkconfig.json", "CMakeCache.txt", "esp-idf/svc/tinyrt_trust.h",
                 "esp-idf/svc/tinyrt_aot_profile.h")}
    args, config = json_input(evidence["flasher_args.json"]), json_input(evidence["config/sdkconfig.json"])
    cache, authority = verify_configuration(config, evidence["CMakeCache.txt"].decode("utf-8"),
                                             evidence["esp-idf/svc/tinyrt_trust.h"].decode("utf-8"))
    runtime = verify_aot_profile(config, cache, evidence["esp-idf/svc/tinyrt_aot_profile.h"])
    expected_files = {hex(offset): name for _, offset, name, _ in FILES}
    require(args.get("flash_files") == expected_files, "flash_files must contain only the four fixed build images")
    settings = args.get("flash_settings")
    require(isinstance(settings, dict) and settings.get("flash_mode") == "dio" and settings.get("flash_freq") == "80m"
            and settings.get("flash_size") in ("keep", "16MB"), "unexpected Flash settings")
    require(args.get("write_flash_args") == ["--flash-mode", "dio", "--flash-size", settings["flash_size"], "--flash-freq", "80m"],
            "unexpected write_flash_args; image merging does not rewrite headers")
    require(isinstance(args.get("extra_esptool_args"), dict) and args["extra_esptool_args"].get("chip") == "esp32s3",
            "flasher must target ESP32-S3")
    image, sources, app_signature_blocks = bytearray(b"\xff" * FLASH_SIZE), [], 0
    for key, offset, name, limit in FILES:
        entry = args.get(key)
        require(isinstance(entry, dict) and entry.get("offset") == hex(offset) and entry.get("file") == name
                and (entry.get("encrypted") is False or entry.get("encrypted") == "false"), f"invalid {key} mapping/encryption flag")
        raw = read_input(build, name, limit)
        if key == "partition-table":
            verify_table(raw)
        elif key == "otadata":
            require(raw == b"\xff" * 8192, "initial otadata must be exactly 8192 erased bytes")
        else:
            blocks = verify_image(raw, key)
            if key == "app":
                app_signature_blocks = blocks
                require(bool(blocks) == bool(config.get("SECURE_BOOT_BUILD_SIGNED_BINARIES")),
                        "app signature framing disagrees with build configuration")
            else:
                require(blocks == 0, "unexpected signed bootloader for developer-kit image")
        image[offset:offset + len(raw)] = raw
        sources.append({"path": name, "offset": offset, "size": len(raw), "sha256": hashlib.sha256(raw).hexdigest()})
    report = {
        "schema": "eebadge.devkit.factory.v1", "image": "factory.bin", "offset": 0,
        "chip": "esp32s3", "size": len(image), "sha256": hashlib.sha256(image).hexdigest(),
        "warning": "DEVELOPER KIT: public demonstration signing key; not production security",
        "trust": {"key_id": 1, "app_id_prefix": "demo.", "public_key_sha256": hashlib.sha256(DEVELOPMENT_PUBLIC).hexdigest(),
                  "aot_authority": authority},
        "runtime": runtime, "performance": False,
        "device_access": False, "test_console": False, "firmware_signature_authenticated": False,
        "app_signature_blocks": app_signature_blocks,
        "empty_partitions": ["nvs", "phy_init", "ota_1", "storage", "app_packages", "app_data"],
        "preinstalled_apps": [], "sources": sources,
        "configuration_sha256": {name: hashlib.sha256(raw).hexdigest() for name, raw in evidence.items()},
        "partitions": [{"label": label, "type": kind, "subtype": sub, "offset": offset, "size": size}
                       for label, kind, sub, offset, size in LAYOUT],
    }
    # Validate all inputs before creating a directory or writing any output.
    output.mkdir(parents=False, exist_ok=False)
    with (output / "factory.bin").open("xb") as stream:
        stream.write(image)
    with (output / "manifest.json").open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(report, ensure_ascii=False, sort_keys=True, indent=2) + "\n")
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("flasher_args", type=Path)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--acknowledge-development-key", action="store_true")
    args = parser.parse_args(argv)
    try:
        report = build_factory(args.flasher_args, args.output_dir,
                               development_key_ack=args.acknowledge_development_key)
        print(json.dumps(report, ensure_ascii=False, sort_keys=True, indent=2))
        return 0
    except (ValueError, OSError, UnicodeError, struct.error, TypeError, KeyError) as error:
        print(f"Factory image generation failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

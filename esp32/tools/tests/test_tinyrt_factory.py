"""Factory image fixtures contain synthetic firmware and public trust only."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

TOOL = Path(__file__).resolve().parents[1] / "tinyrt_factory.py"
RUNTIME_PATCHES = ["0001-exec-env-cancellation.patch", "0002-aot-dbus-writes.patch",
                   "0003-aot-mapping-budget.patch", "0004-esp-idf-native-stack.patch"]
ROWS = [
    ("nvs", 1, 2, 0x9000, 0x4000), ("otadata", 1, 0, 0xD000, 0x2000),
    ("phy_init", 1, 1, 0xF000, 0x1000), ("ota_0", 0, 0x10, 0x10000, 0x300000),
    ("ota_1", 0, 0x11, 0x310000, 0x300000), ("storage", 1, 0x82, 0x610000, 0x500000),
    ("app_packages", 1, 6, 0xB10000, 0x4E0000), ("app_data", 1, 2, 0xFF0000, 0x10000),
]
PUBLIC = bytes.fromhex("046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
                       "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")


def table(rows=ROWS):
    raw = b"".join(struct.pack("<HBBII16sI", 0x50AA, kind, sub, off, size, name.encode(), 0)
                   for name, kind, sub, off, size in rows)
    return (raw + b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(raw).digest()).ljust(3072, b"\xff")


def firmware(payload=b"\x10\x20\x30\x40"):
    raw = bytearray(24)
    raw[:4] = b"\xe9\x01\x02\x4f"
    struct.pack_into("<H", raw, 12, 9)
    raw[23] = 1
    raw.extend(struct.pack("<II", 0x3C000020, len(payload)) + payload)
    checksum = 0xEF
    for byte in payload:
        checksum ^= byte
    raw.extend(b"\0" * (15 - len(raw) % 16))
    raw.append(checksum)
    return bytes(raw) + hashlib.sha256(raw).digest()


def signed_firmware():
    image = firmware().ljust(4096, b"\xff")
    block = bytearray(1196)
    block[:2] = b"\xe7\x02"
    block[4:36] = hashlib.sha256(image).digest()
    block.extend(struct.pack("<I", zlib.crc32(block)) + b"\0" * 16)
    return image + bytes(block).ljust(4096, b"\xff")


class FactoryTests(unittest.TestCase):
    def setUp(self):
        self.assertTrue(TOOL.is_file(), "factory tool is missing")
        spec = importlib.util.spec_from_file_location("factory", TOOL)
        self.tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.tool)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.build = self.base / "build"
        self.output = self.base / "release"
        self.files = {"0x0": "bootloader/bootloader.bin", "0x8000": "partition_table/partition-table.bin",
                      "0xd000": "ota_data_initial.bin", "0x10000": "eebadge.bin"}
        self.args = {"flash_files": self.files, "flash_settings": {"flash_mode": "dio", "flash_size": "keep", "flash_freq": "80m"},
                     "write_flash_args": ["--flash-mode", "dio", "--flash-size", "keep", "--flash-freq", "80m"],
                     "extra_esptool_args": {"chip": "esp32s3"}}
        for (offset, path), key in zip(self.files.items(), ["bootloader", "partition-table", "otadata", "app"]):
            self.args[key] = {"offset": offset, "file": path, "encrypted": "false"}
        self.config = {"IDF_TARGET": "esp32s3", "ESPTOOLPY_FLASHSIZE": "16MB",
                       "TINYRT_TEST_CONSOLE": False, "TINYRT_PERFORMANCE": False,
                       "TINYRT_AOT": False, "SPIRAM": True, "PARTITION_TABLE_OFFSET": 32768,
                       "PARTITION_TABLE_CUSTOM": True, "PARTITION_TABLE_MD5": True,
                       "SECURE_BOOT": False, "SECURE_FLASH_ENC_ENABLED": False,
                       "SECURE_BOOT_BUILD_SIGNED_BINARIES": False}
        self.put("bootloader/bootloader.bin", firmware())
        self.put("partition_table/partition-table.bin", table())
        self.put("ota_data_initial.bin", b"\xff" * 8192)
        self.put("eebadge.bin", firmware(b"test"))
        self.cache = "TINYRT_ALLOW_DEVELOPMENT_KEY:BOOL=ON\nIDF_TARGET:STRING=esp32s3\nCMAKE_PROJECT_NAME:STATIC=eebadge\n"
        self.put("CMakeCache.txt", self.cache.encode())
        self.generate_trust()
        self.generator("generate_tinyrt_profile.py", "--output", self.build / "esp-idf/svc/tinyrt_aot_profile.h")
        self.save_json()

    def put(self, name, data):
        target = self.build / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)

    def save_json(self):
        self.put("flasher_args.json", json.dumps(self.args).encode())
        self.put("config/sdkconfig.json", json.dumps(self.config).encode())

    def generator(self, name, *args):
        result = subprocess.run([sys.executable, "-B", str(TOOL.with_name(name)), *map(str, args)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def generate_trust(self, authority="none"):
        public = self.base / "PUBLIC.sec1";public.write_bytes(PUBLIC)
        trust = self.base / "trust.json"
        trust.write_text(json.dumps({"keys": [{"key_id": 1, "public_key": public.name,
            "app_id_prefix": "demo.", "aot_authority": authority}]}), encoding="utf-8")
        self.generator("generate_tinyrt_trust.py", "--manifest", trust, "--allow-development-key",
                       "--output", self.build / "esp-idf/svc/tinyrt_trust.h")
        self.trust = (self.build / "esp-idf/svc/tinyrt_trust.h").read_text(encoding="utf-8")

    def enable_aot(self):
        # Real generators consume a consistent synthetic provenance tree. No
        # compiler is executed and no handwritten C initializer is substituted.
        digest = lambda value: hashlib.sha256(value).hexdigest()
        encode = lambda value: (json.dumps(value, sort_keys=True) + "\n").encode()
        self.core = self.base / "core"
        toolchain = self.core / "tools/toolchain";toolchain.mkdir(parents=True)
        self.patch_paths = []
        for name in RUNTIME_PATCHES:
            path = self.core / "patches/wamr" / name;path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode());self.patch_paths.append(path)
        compiler_patch = toolchain / "loop-poll.patch";compiler_patch.write_bytes(b"compiler patch")
        self.compiler = self.base / "wamrc.exe";self.compiler.write_bytes(b"fixture compiler")
        options = ["--target=xtensa", "--cpu=esp32s3", "--bounds-checks=1", "--stack-bounds-checks=1",
                   "--opt-level=3", "--size-level=0", "--disable-simd", "--disable-ref-types", "--enable-loop-poll"]
        lock = dict(schema=1, wamr=dict(url="wamr", commit="a"*40), llvm=dict(url="llvm", commit="b"*40),
            patches=["loop-poll.patch", *["../../patches/wamr/"+p for p in RUNTIME_PATCHES]],
            aot_format_version=5, target_options=options)
        self.lock_path = toolchain / "source-lock.json";self.lock_path.write_bytes(encode(lock))
        patches = [dict(name=name, sha256=digest(path.read_bytes()))
                   for name, path in zip(lock["patches"], [compiler_patch, *self.patch_paths])]
        prov = dict(schema=1, source_lock_sha256=digest(self.lock_path.read_bytes()),
                    sources={k:lock[k] for k in ("wamr", "llvm")}, patches=patches,
                    compiler=dict(path=str(self.compiler), sha256=digest(self.compiler.read_bytes())),
                    target_options=options, target_options_sha256=digest(json.dumps(options,separators=(",", ":")).encode()))
        self.provenance = self.base / "provenance.json";self.provenance.write_bytes(encode(prov))
        self.release = dict(schema=1, provenance_sha256=digest(self.provenance.read_bytes()),
            compiler_patch_sha256=digest(b"".join(bytes.fromhex(p["sha256"]) for p in patches)),
            runtime_patch_sha256=digest(b"".join(bytes.fromhex(p["sha256"]) for p in patches[1:])),
            runtime_abi_revision=1, signing_key_id=1, signing_key_sha256=digest(PUBLIC), development=True)
        self.release_path = self.base / "release-profile.json";self.release_path.write_bytes(encode(self.release))
        self.cache += (f"TINYRT_ROOT:PATH={self.core}\nTINYRT_AOT_PROVENANCE:FILEPATH={self.provenance}\n"
                       f"TINYRT_AOT_RELEASE_PROFILE:FILEPATH={self.release_path}\n")
        self.put("CMakeCache.txt", self.cache.encode())
        patch_args = [arg for path in self.patch_paths for arg in ("--runtime-patch", path)]
        self.generator("generate_tinyrt_profile.py", "--enable-aot", "--source-lock", self.lock_path,
            "--provenance", self.provenance, "--release-profile", self.release_path, *patch_args,
            "--target-arch", "xtensa", "--target-cpu", "esp32s3",
            "--output", self.build / "esp-idf/svc/tinyrt_aot_profile.h")
        self.generate_trust("development")
        self.config["TINYRT_AOT"] = True;self.save_json()

    def run_tool(self):
        return self.tool.build_factory(self.build / "flasher_args.json", self.output, development_key_ack=True)

    def rejected(self, message):
        with self.assertRaisesRegex((ValueError, OSError), message):
            self.run_tool()
        self.assertFalse(self.output.exists())

    def test_clean_exact_image_and_deterministic_manifest(self):
        report = self.run_tool()
        blob = (self.output / "factory.bin").read_bytes()
        self.assertEqual(len(blob), 0x1000000)
        for offset, path in self.files.items():
            source = (self.build / path).read_bytes()
            self.assertEqual(blob[int(offset, 0):int(offset, 0) + len(source)], source)
        for start, end in [(0x9000, 0xD000), (0xF000, 0x10000), (0x310000, 0x1000000)]:
            self.assertEqual(blob[start:end], b"\xff" * (end - start))
        self.assertEqual(report["sha256"], hashlib.sha256(blob).hexdigest())
        self.assertFalse(report["device_access"])
        self.assertEqual(report["trust"]["app_id_prefix"], "demo.")
        self.assertEqual(report["trust"]["aot_authority"], "none")
        self.assertEqual(report["runtime"]["backends"], ["wasm"])
        self.assertFalse(report["runtime"]["aot"]["enabled"])
        self.assertFalse(report["performance"])
        self.assertFalse(report["firmware_signature_authenticated"])
        manifest = (self.output / "manifest.json").read_bytes()
        self.output = self.base / "again"
        self.run_tool()
        self.assertEqual((self.output / "manifest.json").read_bytes(), manifest)
        self.assertEqual((self.output / "factory.bin").read_bytes(), blob)

    def test_refuses_existing_output(self):
        self.output.mkdir()
        (self.output / "mine.txt").write_text("keep")
        with self.assertRaises(FileExistsError):
            self.run_tool()
        self.assertEqual((self.output / "mine.txt").read_text(), "keep")

    def test_requires_development_ack(self):
        with self.assertRaisesRegex(ValueError, "development"):
            self.tool.build_factory(self.build / "flasher_args.json", self.output)
        self.assertFalse(self.output.exists())

    def test_requires_explicit_test_console_off(self):
        for value in [True, "false", None]:
            self.config["TINYRT_TEST_CONSOLE"] = value
            self.save_json()
            self.rejected("console")

    def test_requires_explicit_aot_and_performance_configuration(self):
        for key, values in [("TINYRT_AOT", [None, "false"]), ("TINYRT_PERFORMANCE", [True, None, "false"])]:
            for value in values:
                with self.subTest(key=key, value=value):
                    self.config[key] = value;self.save_json();self.rejected("AOT|performance")
            self.config[key] = False
        self.save_json()

    def test_aot_actual_generator_interoperability_and_manifest(self):
        self.enable_aot()
        report = self.run_tool()
        self.assertEqual(report["trust"]["aot_authority"], "development")
        self.assertEqual(report["runtime"]["package_formats"], [1])
        self.assertEqual(report["runtime"]["backends"], ["wasm", "aot"])
        aot = report["runtime"]["aot"]
        self.assertTrue(aot["enabled"] and aot["allow_development"])
        self.assertTrue(aot["activation_requires_platform_and_guard"])
        self.assertEqual((aot["target_arch"], aot["target_cpu"], aot["runtime_abi_revision"], aot["safety_flags"]),
                         ("xtensa", "esp32s3", 1, 7))
        self.assertEqual(aot["provenance_sha256"], self.release["provenance_sha256"])
        self.assertEqual(len(aot["compat_id"]), 64)
        self.assertIn("esp-idf/svc/tinyrt_aot_profile.h", report["configuration_sha256"])
        self.assertNotIn(str(self.base), json.dumps(report))

    def test_aot_requires_development_signer_profile_and_matching_generated_header(self):
        self.enable_aot()
        original = self.release.copy()
        for key, value in [("development", False), ("signing_key_id", 2), ("signing_key_sha256", "1"*64)]:
            self.release = {**original, key:value};self.release_path.write_text(json.dumps(self.release), encoding="utf-8")
            with self.subTest(key=key):self.rejected("development|signing|profile")
        self.release_path.write_text(json.dumps(original), encoding="utf-8")
        header = (self.build / "esp-idf/svc/tinyrt_aot_profile.h").read_bytes()
        for change in [header.replace(b"esp32s3", b"esp32s31"), header.replace(b"0xaa", b"0xab", 1),
                       header+b"#define EXTRA 1\n", b"invalid"]:
            self.put("esp-idf/svc/tinyrt_aot_profile.h", change);self.rejected("profile")

    def test_aot_revalidates_inputs_and_requires_paths_and_psram(self):
        self.enable_aot()
        for path in [self.compiler, self.provenance, self.lock_path, *self.patch_paths]:
            original = path.read_bytes();path.write_bytes(original+b"!")
            with self.subTest(path=path.name):self.rejected("compiler|profile|source|patch|provenance|JSON|Extra data")
            path.write_bytes(original)
        for key in ("TINYRT_ROOT", "TINYRT_AOT_PROVENANCE", "TINYRT_AOT_RELEASE_PROFILE"):
            modified = "\n".join(line for line in self.cache.splitlines() if not line.startswith(key+":"))
            self.put("CMakeCache.txt", modified.encode());self.rejected("AOT")
        self.put("CMakeCache.txt", self.cache.encode())
        self.config["SPIRAM"] = False;self.save_json();self.rejected("PSRAM")

    def test_strict_authority_and_disabled_profile_do_not_accept_extra_c(self):
        baseline = self.trust
        for change in [baseline.replace("AUTHORITY_NONE", "AUTHORITY_RELEASE"),
                       baseline.replace("AUTHORITY_NONE", "AUTHORITY_DEVELOPMENT"),
                       baseline.replace(".key_id=1u", ".key_id=2u"),
                       baseline.replace("0x6b", "0x6c", 1), baseline+"#define EXTRA 1\n"]:
            self.put("esp-idf/svc/tinyrt_trust.h", change.encode());self.rejected("trust")
        self.put("esp-idf/svc/tinyrt_trust.h", baseline.encode())
        self.put("esp-idf/svc/tinyrt_aot_profile.h", b"invalid");self.rejected("profile")
        self.enable_aot()
        for authority in ("NONE", "RELEASE"):
            self.put("esp-idf/svc/tinyrt_trust.h", self.trust.replace("AUTHORITY_DEVELOPMENT", "AUTHORITY_"+authority).encode())
            self.rejected("trust")

    def test_requires_development_trust_opt_in(self):
        self.put("CMakeCache.txt", b"TINYRT_ALLOW_DEVELOPMENT_KEY:BOOL=OFF\n")
        self.rejected("development")

    def test_rejects_zero_or_broad_trust(self):
        for content in [self.trust.replace('"demo."', '""'), self.trust.replace("COUNT 1", "COUNT 0")]:
            self.put("esp-idf/svc/tinyrt_trust.h", content.encode())
            self.rejected("trust")

    def test_rejects_old_layout_and_corrupt_md5(self):
        old = list(ROWS)
        old[5] = ("storage", 1, 0x82, 0x610000, 0x900000)
        self.put("partition_table/partition-table.bin", table(old))
        self.rejected("partition")
        damaged = bytearray(table());damaged[280] ^= 1
        self.put("partition_table/partition-table.bin", damaged)
        self.rejected("MD5")

    def test_rejects_other_three_half_mib_ota_layout(self):
        previous = list(ROWS)
        previous[3] = ("ota_0", 0, 0x10, 0x10000, 0x380000)
        previous[4] = ("ota_1", 0, 0x11, 0x390000, 0x380000)
        previous[5] = ("storage", 1, 0x82, 0x710000, 0x500000)
        previous[6] = ("app_packages", 1, 6, 0xC10000, 0x3E0000)
        self.put("partition_table/partition-table.bin", table(previous))
        self.rejected("partition")

    def test_rejects_extra_or_relocated_flash_files(self):
        self.args["flash_files"]["0x9000"] = "nvs.bin"
        self.save_json();self.rejected("flash_files")
        del self.args["flash_files"]["0x9000"]
        self.args["flash_files"]["0x0"] = "../bootloader.bin"
        self.save_json();self.rejected("flash_files")

    def test_rejects_duplicate_json_keys(self):
        raw = json.dumps(self.args)
        self.put("flasher_args.json", ('{"flash_files":{},' + raw[1:]).encode())
        self.rejected("duplicate")

    def test_rejects_chip_flash_size_encryption_and_nonempty_otadata(self):
        self.config["IDF_TARGET"] = "esp32";self.save_json();self.rejected("ESP32-S3")
        self.config["IDF_TARGET"] = "esp32s3"
        self.config["ESPTOOLPY_FLASHSIZE"] = "8MB";self.save_json();self.rejected("16 MiB")
        self.config["ESPTOOLPY_FLASHSIZE"] = "16MB"
        self.config["SECURE_FLASH_ENC_ENABLED"] = True;self.save_json();self.rejected("encrypted")
        self.config["SECURE_FLASH_ENC_ENABLED"] = False;self.save_json()
        self.put("ota_data_initial.bin", b"\0" * 8192);self.rejected("otadata")

    def test_rejects_truncated_corrupt_or_oversize_firmware(self):
        for data in [b"\xe9", firmware()[:-1], firmware()[:-1] + b"\0", b"\xff" * (0x300000 + 1)]:
            self.put("eebadge.bin", data);self.rejected("image|firmware|app|input size")

    def test_signed_trailer_structure_without_authentication_claim(self):
        self.put("eebadge.bin", signed_firmware())
        self.config["SECURE_BOOT_BUILD_SIGNED_BINARIES"] = True;self.save_json()
        report = self.run_tool()
        self.assertEqual(report["app_signature_blocks"], 1)
        self.assertFalse(report["firmware_signature_authenticated"])

    def test_rejects_bad_signature_trailer(self):
        data = bytearray(signed_firmware());data[4096 + 40] ^= 1
        self.put("eebadge.bin", data)
        self.config["SECURE_BOOT_BUILD_SIGNED_BINARIES"] = True;self.save_json()
        self.rejected("signature")

    def test_cli_and_no_output_on_error(self):
        result = subprocess.run([sys.executable, str(TOOL), str(self.build / "flasher_args.json"),
                                 "--output-dir", str(self.output), "--acknowledge-development-key"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)["size"], 0x1000000)


if __name__ == "__main__":
    unittest.main()

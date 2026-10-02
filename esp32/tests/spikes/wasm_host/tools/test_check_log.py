"""离线验证日志验收器，使用独立手写样本和固定的真实日志回归样本。"""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


CHECKER = Path(__file__).with_name("check_log.py")
HOST_LOG = """PROBE,config,platform=host,mode=classic,wamr=2.4.5,metering=1,memprot=na
PROBE,case,name=hello,pass=1,result=42
PROBE,case,name=invalid_module,pass=1,error=bad wasm
PROBE,case,name=oob,pass=1,error=out of bounds
PROBE,case,name=grow_huge,pass=1,result=-1
PROBE,case,name=spin_pure,pass=1,error=instruction limit
PROBE,case,name=spin_calls,pass=1,error=instruction limit,calls=17
PROBE,cycles,count=50,pass=1,alloc_before=320,alloc_after=320,peak_bytes=40960
PROBE,summary,pass=1,failures=0,alloc_bytes=0,alloc_count=0
"""

# 保留真实 host-probe.log 中的记录，避免测试依赖本地构建产物存在。
CAPTURED_HOST_LOG = """1: PROBE,config,platform=host,mode=classic,wamr=2.4.5,metering=1,memprot=na
1: PROBE,case,name=hello,pass=1,ret=43,host_calls=1,elapsed_us=140
1: PROBE,case,name=invalid_module,pass=1
1: PROBE,trap,name=oob,detail=Exception: out of bounds memory access
1: PROBE,case,name=oob,pass=1,ret=0,host_calls=0,elapsed_us=95
1: PROBE,case,name=grow_huge,pass=1,ret=-1,host_calls=0,elapsed_us=71
1: PROBE,trap,name=spin_pure,detail=Exception: instruction limit exceeded
1: PROBE,case,name=spin_pure,pass=1,ret=0,host_calls=0,elapsed_us=538
1: PROBE,trap,name=spin_calls,detail=Exception: instruction limit exceeded
1: PROBE,case,name=spin_calls,pass=1,ret=0,host_calls=20000,elapsed_us=1422
1: PROBE,cycles,count=50,pass=1,alloc_before=32,alloc_after=32,peak_bytes=13386
1: PROBE,summary,pass=1,failures=0,alloc_bytes=0,alloc_count=0
"""


class CheckLogTests(unittest.TestCase):
    def run_checker(self, contents, *arguments):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "probe.log"
            log.write_text(contents, encoding="utf-8")
            return subprocess.run(
                [sys.executable, str(CHECKER), str(log), *arguments],
                capture_output=True, text=True, encoding="utf-8", check=False,
            )

    def assert_accepted(self, contents, *arguments):
        result = self.run_checker(contents, *arguments)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(result.stdout.strip())
        self.assertNotIn("Traceback", result.stdout + result.stderr)

    def assert_rejected(self, contents, *arguments):
        result = self.run_checker(contents, *arguments)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertTrue((result.stdout + result.stderr).strip())
        self.assertNotIn("Traceback", result.stdout + result.stderr)

    def test_accepts_complete_host_run(self):
        self.assert_accepted(HOST_LOG, "--platform", "host")

    def test_accepts_esp_prefixes_and_colored_records(self):
        log = HOST_LOG.replace("platform=host", "platform=esp32s3").replace("memprot=na", "memprot=1")
        prefixed = "Booting firmware\n" + "\n".join(
            "\x1b[0;32mI (381) wasm_probe: " + line + "\x1b[0m"
            for line in log.splitlines()
        ) + "\nMain task returned\n"
        self.assert_accepted(prefixed, "--platform", "esp32s3")

    def test_accepts_extra_cycles_and_varied_exception_text(self):
        log = HOST_LOG.replace("count=50,", "count=75,")
        log = log.replace("out of bounds", "Exception: memory access denied")
        self.assert_accepted(log)

    def test_accepts_captured_host_trap_diagnostics(self):
        self.assert_accepted(CAPTURED_HOST_LOG, "--platform", "host")

    def test_accepts_heap_diagnostics_without_changing_run_stages(self):
        lines = HOST_LOG.replace("platform=host", "platform=esp32s3").replace("memprot=na", "memprot=1").splitlines()
        lines.insert(1, "PROBE,heap,tag=before,int_free=98304,int_largest=65536,psram_free=7000000,psram_largest=6000000,stack_min=3900")
        lines.insert(-1, "PROBE,heap,tag=after,int_free=98112,int_largest=65536,psram_free=7000000,psram_largest=6000000,stack_min=2800")
        self.assert_accepted("\n".join(lines), "--platform", "esp32s3")

    def test_diagnostics_do_not_substitute_for_case_results(self):
        self.assert_rejected("\n".join(
            line for line in CAPTURED_HOST_LOG.splitlines() if "PROBE,case,name=oob," not in line
        ))

    def test_rejects_panic_in_diagnostics(self):
        for kind in ("trap", "heap"):
            with self.subTest(kind=kind):
                self.assert_rejected(HOST_LOG + "PROBE," + kind + ",detail=Guru Meditation panic\n")

    def test_rejects_explicit_error_even_with_complete_passing_run(self):
        for error in ("PROBE,error,phase=init\n", "PROBE,error,phase=open,detail=allocation failed\n"):
            with self.subTest(error=error):
                self.assert_rejected(error + HOST_LOG)
                self.assert_rejected(HOST_LOG + error)

    def test_rejects_missing_config(self):
        self.assert_rejected("\n".join(HOST_LOG.splitlines()[1:]))

    def test_rejects_each_missing_case(self):
        for name in ("hello", "invalid_module", "oob", "grow_huge", "spin_pure", "spin_calls"):
            with self.subTest(name=name):
                self.assert_rejected("\n".join(
                    line for line in HOST_LOG.splitlines() if "name=" + name + "," not in line
                ))

    def test_rejects_missing_cycles(self):
        self.assert_rejected("\n".join(
            line for line in HOST_LOG.splitlines() if not line.startswith("PROBE,cycles,")
        ))

    def test_rejects_missing_summary(self):
        self.assert_rejected("\n".join(HOST_LOG.splitlines()[:-1]))

    def test_rejects_any_failed_record(self):
        for index in range(1, 9):
            with self.subTest(line=index):
                lines = HOST_LOG.splitlines()
                lines[index] = lines[index].replace("pass=1", "pass=0")
                self.assert_rejected("\n".join(lines))

    def test_rejects_failed_flag_on_config(self):
        self.assert_rejected(HOST_LOG.replace("memprot=na", "memprot=na,pass=0"))

    def test_rejects_short_cycle_run(self):
        self.assert_rejected(HOST_LOG.replace("count=50,", "count=49,"))

    def test_rejects_cycle_allocation_drift(self):
        self.assert_rejected(HOST_LOG.replace("alloc_after=320", "alloc_after=321"))

    def test_rejects_nonzero_summary_allocations_or_failures(self):
        for field in ("failures", "alloc_bytes", "alloc_count"):
            with self.subTest(field=field):
                self.assert_rejected(HOST_LOG.replace(field + "=0", field + "=1"))

    def test_rejects_platform_mismatch(self):
        self.assert_rejected(HOST_LOG, "--platform", "esp32s3")

    def test_rejects_unknown_platform(self):
        self.assert_rejected(HOST_LOG.replace("platform=host", "platform=other"))

    def test_rejects_esp_without_memory_protection(self):
        for protection in ("na", "0", "", "yes"):
            with self.subTest(protection=protection):
                self.assert_rejected(HOST_LOG.replace("platform=host", "platform=esp32s3")
                                     .replace("memprot=na", "memprot=" + protection))

    def test_rejects_wrong_runtime_configuration(self):
        for original, replacement in (
            ("mode=classic", "mode=fast"),
            ("wamr=2.4.5", "wamr=2.4.4"),
            ("metering=1", "metering=0"),
            ("memprot=na", "memprot=0"),
        ):
            with self.subTest(field=original):
                self.assert_rejected(HOST_LOG.replace(original, replacement))

    def test_rejects_panic_anywhere_in_log(self):
        for marker in ("panic", "PANIC", "Guru Meditation Error", "guru meditation"):
            for position in ("before", "after"):
                with self.subTest(marker=marker, position=position):
                    self.assert_rejected(marker + "\n" + HOST_LOG if position == "before"
                                         else HOST_LOG + marker + "\n")

    def test_rejects_explicit_runtime_failure_markers(self):
        for marker in (
            "ASSERTION FAILED: shared/platform/platform_api_vmcore.h",
            "assert failed: heap_caps_free heap_caps_base.c:67 (heap != NULL)",
            "abort() was called at PC 0x40381234 on core 0",
            "CORRUPT HEAP: Bad tail at 0x3c100010. Expected 0xbaad5678",
            "Stack smashing protect failure!",
            "E (5531) task_wdt: Task watchdog got triggered. The following tasks/users did not reset the watchdog",
            "assertion failed: allocator accounting mismatch",
            "\x1b[0;31mASSERTION \x1b[0mFAILED: corrupted runtime state",
        ):
            for position in ("before", "after"):
                with self.subTest(marker=marker, position=position):
                    self.assert_rejected(marker + "\n" + HOST_LOG if position == "before"
                                         else HOST_LOG + marker + "\n")

    def test_rejects_duplicate_case(self):
        self.assert_rejected(HOST_LOG.replace("PROBE,case,name=hello,pass=1,result=42\n",
                                             "PROBE,case,name=hello,pass=1,result=42\n" * 2))

    def test_rejects_two_complete_runs(self):
        self.assert_rejected(HOST_LOG + HOST_LOG)

    def test_rejects_partial_runs_that_together_cover_all_cases(self):
        lines = HOST_LOG.splitlines()
        self.assert_rejected("\n".join(lines[:4] + [lines[0]] + lines[4:]))

    def test_rejects_records_after_summary(self):
        self.assert_rejected(HOST_LOG + "PROBE,case,name=hello,pass=1\n")

    def test_rejects_cycles_before_cases(self):
        lines = HOST_LOG.splitlines()
        self.assert_rejected("\n".join([lines[0], lines[7]] + lines[1:7] + [lines[8]]))

    def test_rejects_duplicate_cycles(self):
        lines = HOST_LOG.splitlines()
        self.assert_rejected("\n".join(lines[:8] + [lines[7], lines[8]]))

    def test_rejects_missing_required_fields(self):
        for field in (
            "platform=host", "mode=classic", "wamr=2.4.5", "metering=1", "memprot=na",
            "name=hello", "pass=1", "count=50", "alloc_before=320", "alloc_after=320",
            "peak_bytes=40960", "failures=0", "alloc_bytes=0", "alloc_count=0",
        ):
            with self.subTest(field=field):
                self.assert_rejected(HOST_LOG.replace("," + field, "", 1))

    def test_rejects_bad_numeric_fields_without_crashing(self):
        for field in ("count=50", "alloc_before=320", "alloc_after=320", "peak_bytes=40960",
                      "failures=0", "alloc_bytes=0", "alloc_count=0"):
            for value in ("", "-1", "+0", "1.0", "nan", "1e9", "0x0", "\u0660", "9" * 5000):
                with self.subTest(field=field, value=value[:20]):
                    key = field.split("=", 1)[0]
                    self.assert_rejected(HOST_LOG.replace(field, key + "=" + value))

    def test_rejects_malformed_pass_flags(self):
        for value in ("", "true", "01", "2", "1.0"):
            with self.subTest(value=value):
                self.assert_rejected(HOST_LOG.replace("pass=1", "pass=" + value, 1))

    def test_rejects_duplicate_or_malformed_fields(self):
        for extra in (",pass=0", ",pass=1", ",broken", ",=value", ","):
            with self.subTest(extra=extra):
                self.assert_rejected(HOST_LOG.replace("result=42", "result=42" + extra))

    def test_rejects_unknown_case_or_record(self):
        self.assert_rejected(HOST_LOG.replace("name=hello", "name=unknown"))
        self.assert_rejected(HOST_LOG.replace("PROBE,case,name=hello", "PROBE,unknown,name=hello"))

    def test_rejects_joined_probe_records(self):
        self.assert_rejected(HOST_LOG.replace("result=42\nPROBE,", "result=42PROBE,"))

    def test_rejects_empty_or_unrelated_log(self):
        self.assert_rejected("")
        self.assert_rejected("boot succeeded\nall tests passed\n")

    def test_reports_unreadable_file_without_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            result = subprocess.run(
                [sys.executable, str(CHECKER), str(Path(directory) / "missing.log")],
                capture_output=True, text=True, encoding="utf-8", check=False,
            )
        self.assertEqual(result.returncode, 1)
        self.assertTrue(result.stderr.strip())
        self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()

"""验收一次完整的 WAMR 实验日志；仅依赖 Python 标准库。"""

import argparse
from pathlib import Path
import re
import sys


CASES = frozenset({"hello", "invalid_module", "oob", "grow_huge", "spin_pure", "spin_calls"})
ANSI_ESCAPE = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
FIELD_NAME = re.compile(r"[a-z][a-z0-9_]*\Z")
UNSIGNED_DECIMAL = re.compile(r"[0-9]{1,20}\Z")
FAILURE_MARKER = re.compile(
    r"panic|guru\s+meditation|assert(?:ion)?\s+failed|abort\(\)\s+was\s+called"
    r"|corrupt\s+heap|stack\s+smashing|task\s+watchdog\s+got\s+triggered",
    flags=re.IGNORECASE,
)


def parse_record(record):
    """只解析 PROBE 记录，拒绝重复字段以及同一行粘连的多条记录。"""
    if record.count("PROBE,") != 1:
        raise ValueError("multiple PROBE records on one line")
    parts = record.split(",")
    fields = {}
    for part in parts[2:]:
        key, separator, value = part.partition("=")
        if not separator or not FIELD_NAME.fullmatch(key):
            raise ValueError("malformed key=value field")
        if key in fields:
            raise ValueError("duplicate field: " + key)
        fields[key] = value
    if "pass" in fields and fields["pass"] != "1":
        raise ValueError("pass must be 1")
    return parts[1], fields


def number(fields, name):
    """限制格式和长度，避免异常数值或 Python 的超长整数转换异常。"""
    value = fields.get(name, "")
    if not UNSIGNED_DECIMAL.fullmatch(value):
        raise ValueError(name + " must be an unsigned decimal integer")
    parsed = int(value)
    if parsed > 18446744073709551615:
        raise ValueError(name + " exceeds the unsigned 64-bit range")
    return parsed


def require_pass(fields):
    if fields.get("pass") != "1":
        raise ValueError("missing successful pass=1 flag")


def validate_log(contents, expected_platform=None):
    """按阶段验收，不能用后续运行的记录补齐前一次运行。"""
    contents = ANSI_ESCAPE.sub("", contents)
    failure = FAILURE_MARKER.search(contents)
    if failure:
        raise ValueError("runtime failure marker found in log: " + failure.group(0))

    phase = "config"
    seen_cases = set()
    platform = None
    cycles = 0
    for line_number, line in enumerate(contents.splitlines(), start=1):
        marker = line.find("PROBE,")
        if marker < 0:
            continue
        try:
            kind, fields = parse_record(line[marker:].strip())
            # 诊断记录不作为通过依据，也不推进完整运行的验收阶段。
            if kind in ("trap", "heap"):
                continue
            if kind == "error":
                raise ValueError("PROBE,error reported a runtime error")
            if kind == "config":
                if phase != "config":
                    raise ValueError("duplicate config or multiple runs")
                platform = fields.get("platform")
                if platform not in ("host", "esp32s3"):
                    raise ValueError("platform must be host or esp32s3")
                if expected_platform is not None and platform != expected_platform:
                    raise ValueError("platform does not match --platform")
                if fields.get("mode") != "classic":
                    raise ValueError("mode must be classic")
                if fields.get("wamr") != "2.4.5":
                    raise ValueError("wamr must be 2.4.5")
                if fields.get("metering") != "1":
                    raise ValueError("metering must be 1")
                if fields.get("memprot") not in ("na", "1"):
                    raise ValueError("memprot must be na or 1")
                if platform == "esp32s3" and fields["memprot"] != "1":
                    raise ValueError("esp32s3 requires memprot=1")
                phase = "cases"
            elif kind == "case":
                if phase != "cases":
                    raise ValueError("case must follow config and precede cycles")
                name = fields.get("name")
                if name not in CASES:
                    raise ValueError("unknown or missing case name")
                if name in seen_cases:
                    raise ValueError("duplicate case: " + name)
                require_pass(fields)
                seen_cases.add(name)
            elif kind == "cycles":
                if phase != "cases":
                    raise ValueError("cycles must appear once after all cases")
                missing = CASES - seen_cases
                if missing:
                    raise ValueError("missing cases before cycles: " + ", ".join(sorted(missing)))
                require_pass(fields)
                cycles = number(fields, "count")
                if cycles < 50:
                    raise ValueError("at least 50 cycles are required")
                before = number(fields, "alloc_before")
                after = number(fields, "alloc_after")
                number(fields, "peak_bytes")
                if before != after:
                    raise ValueError("cycle allocations did not return to their baseline")
                phase = "summary"
            elif kind == "summary":
                if phase != "summary":
                    raise ValueError("summary must appear once after cycles")
                require_pass(fields)
                for field in ("failures", "alloc_bytes", "alloc_count"):
                    if number(fields, field) != 0:
                        raise ValueError(field + " must return to zero")
                phase = "done"
            else:
                raise ValueError("unknown PROBE record type")
        except ValueError as error:
            raise ValueError("line " + str(line_number) + ": " + str(error)) from None

    if phase != "done":
        missing = []
        if platform is None:
            missing.append("config")
        missing.extend(sorted(CASES - seen_cases))
        if phase in ("config", "cases"):
            missing.append("cycles")
        missing.append("summary")
        raise ValueError("incomplete run; missing: " + ", ".join(missing))
    return platform, cycles


def main(argv=None):
    parser = argparse.ArgumentParser(description="Validate one complete WAMR probe run.")
    parser.add_argument("log", type=Path, help="UTF-8 log file to validate")
    parser.add_argument("--platform", choices=("host", "esp32s3"))
    args = parser.parse_args(argv)
    try:
        contents = args.log.read_text(encoding="utf-8-sig")
        platform, cycles = validate_log(contents, args.platform)
    except (OSError, UnicodeError, ValueError) as error:
        print("REJECT: " + str(error), file=sys.stderr)
        return 1
    print("PASS: " + platform + "; 6 cases; " + str(cycles) + " cycles; allocations returned to zero")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""使用 Python 标准库生成最小 Wasm 试验夹具，不依赖 WASI SDK 或 wat2wasm。"""

from pathlib import Path


FIXTURES = Path(__file__).resolve().parent.parent / "fixtures"


def uleb(value: int) -> bytes:
    """编码非负整数，供段长度、索引和无符号立即数使用。"""
    if value < 0:
        raise ValueError("ULEB128 cannot encode a negative value")
    result = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        result.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(result)


def sleb(value: int) -> bytes:
    """i32.const 使用有符号 LEB128，包括本夹具中的正数常量。"""
    result = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        finished = (value == 0 and not byte & 0x40) or (
            value == -1 and byte & 0x40
        )
        result.append(byte if finished else byte | 0x80)
        if finished:
            return bytes(result)


def vector(items: list[bytes]) -> bytes:
    return uleb(len(items)) + b"".join(items)


def name(value: str) -> bytes:
    encoded = value.encode("utf-8")
    return uleb(len(encoded)) + encoded


def section(section_id: int, payload: bytes) -> bytes:
    return bytes([section_id]) + uleb(len(payload)) + payload


def i32_const(value: int) -> bytes:
    return b"\x41" + sleb(value)


def function_body(instructions: bytes) -> bytes:
    # 函数均无局部变量；最后一个 end 结束函数体。
    body = b"\x00" + instructions + b"\x0b"
    return uleb(len(body)) + body


def build_probe() -> bytes:
    i32 = b"\x7f"
    types = vector([
        b"\x60" + vector([i32, i32]) + vector([i32]),
        b"\x60" + vector([i32]) + vector([i32]),
        b"\x60" + vector([]) + vector([i32]),
    ])
    imports = vector([name("env") + name("host_add") + b"\x00\x00"])
    functions = vector([uleb(index) for index in [1, 2, 2, 2, 2]])
    memories = vector([b"\x01" + uleb(1) + uleb(2)])
    exports = vector([
        name("memory") + b"\x02\x00",
        *[
            name(export_name) + b"\x00" + uleb(index)
            for index, export_name in enumerate(
                ["run", "oob", "grow_huge", "spin_pure", "spin_calls"], start=1
            )
        ],
    ])
    call_host_add = b"\x10\x00"
    loop_start = b"\x03\x40"
    loop_back_and_end = b"\x0c\x00\x0b"
    code = vector([
        function_body(b"\x20\x00" + i32_const(1) + call_host_add),
        function_body(
            i32_const(131072) + i32_const(1) + b"\x36\x02\x00" + i32_const(0)
        ),
        function_body(i32_const(1024) + b"\x40\x00"),
        function_body(loop_start + loop_back_and_end + i32_const(0)),
        function_body(
            loop_start + i32_const(1) + i32_const(2) + call_host_add
            + b"\x1a" + loop_back_and_end + i32_const(0)
        ),
    ])
    return b"\x00asm\x01\x00\x00\x00" + b"".join([
        section(1, types),
        section(2, imports),
        section(3, functions),
        section(5, memories),
        section(7, exports),
        section(10, code),
    ])


PROBE_WAT = """;; 自动生成的可读语义说明；生成器直接编码 Wasm，不解析此文件。
;; 重新生成：python esp32/tests/spikes/wasm_host/tools/make_fixtures.py
(module
  (import "env" "host_add" (func $host_add (param i32 i32) (result i32)))
  (memory (export "memory") 1 2)

  (func (export "run") (param $x i32) (result i32)
    local.get $x
    i32.const 1
    call $host_add)

  (func (export "oob") (result i32)
    ;; 最大内存为 131072 字节，此地址即使增长后仍越界。
    i32.const 131072
    i32.const 1
    i32.store align=4
    i32.const 0)

  (func (export "grow_huge") (result i32)
    i32.const 1024
    memory.grow)

  (func (export "spin_pure") (result i32)
    (loop $again
      br $again)
    ;; 结构化类型检查需要结果；无限循环不会执行到此处。
    i32.const 0)

  (func (export "spin_calls") (result i32)
    (loop $again
      i32.const 1
      i32.const 2
      call $host_add
      drop
      br $again)
    i32.const 0))
"""


def make_header(wasm: bytes) -> str:
    rows = [
        "    " + ", ".join(f"0x{byte:02x}" for byte in wasm[start:start + 12]) + ","
        for start in range(0, len(wasm), 12)
    ]
    return "\n".join([
        "/* 自动生成：请修改 tools/make_fixtures.py 后重新生成。 */",
        "#ifndef EEBADGE_WASM_HOST_PROBE_WASM_H",
        "#define EEBADGE_WASM_HOST_PROBE_WASM_H",
        "",
        "const unsigned char probe_wasm[] = {",
        *rows,
        "};",
        f"const unsigned int probe_wasm_len = {len(wasm)}u;",
        "",
        "#endif /* EEBADGE_WASM_HOST_PROBE_WASM_H */",
        "",
    ])


def main() -> None:
    wasm = build_probe()
    FIXTURES.mkdir(parents=True, exist_ok=True)
    (FIXTURES / "probe.wasm").write_bytes(wasm)
    (FIXTURES / "probe_wasm.h").write_text(make_header(wasm), encoding="utf-8", newline="\n")
    (FIXTURES / "probe.wat").write_text(PROBE_WAT, encoding="utf-8", newline="\n")
    print(f"Generated probe.wasm ({len(wasm)} bytes), probe_wasm.h, and probe.wat")


if __name__ == "__main__":
    main()

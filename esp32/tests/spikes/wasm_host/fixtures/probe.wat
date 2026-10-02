;; 自动生成的可读语义说明；生成器直接编码 Wasm，不解析此文件。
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

import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import test from "node:test";
import { Worker, isMainThread, parentPort, workerData } from "node:worker_threads";

const fixtureDirectory = new URL("../fixtures/", import.meta.url);
const wasmPath = new URL("probe.wasm", fixtureDirectory);
const headerPath = new URL("probe_wasm.h", fixtureDirectory);
const pageBytes = 65536;

if (!isMainThread) {
  // 死循环只能在独立 Worker 中执行，主线程始终保留终止能力。
  const calls = new Int32Array(workerData.calls);
  const instance = new WebAssembly.Instance(new WebAssembly.Module(workerData.bytes), {
    env: {
      host_add(a, b) {
        assert.equal(a, 1);
        assert.equal(b, 2);
        Atomics.add(calls, 0, 1);
        return a + b;
      },
    },
  });
  parentPort.postMessage({ state: "entered" });
  const result = instance.exports[workerData.exportName]();
  parentPort.postMessage({ state: "returned", result });
} else {
  test("generated probe.wasm exists", () => {
    assert.ok(
      existsSync(wasmPath),
      "Missing probe.wasm; run python esp32/tests/spikes/wasm_host/tools/make_fixtures.py",
    );
  });

  if (existsSync(wasmPath)) {
    const bytes = readFileSync(wasmPath);

    function instantiate(hostAdd = (a, b) => a + b) {
      return new WebAssembly.Instance(new WebAssembly.Module(bytes), {
        env: { host_add: hostAdd },
      });
    }

    test("probe is valid and exposes the host-call and fault-probe interface", () => {
      assert.equal(WebAssembly.validate(bytes), true);
      const module = new WebAssembly.Module(bytes);
      assert.deepEqual(WebAssembly.Module.imports(module), [
        { module: "env", name: "host_add", kind: "function" },
      ]);
      const exports = instantiate().exports;
      for (const name of ["run", "oob", "grow_huge", "spin_pure", "spin_calls"]) {
        assert.equal(typeof exports[name], "function", `Missing function export: ${name}`);
      }
      assert.ok(exports.memory instanceof WebAssembly.Memory);
    });

    test("run forwards x and 1 to host_add and returns the host result", () => {
      const seen = [];
      const instance = instantiate((a, b) => {
        seen.push([a, b]);
        return a + b;
      });
      assert.equal(instance.exports.run(42), 43);
      assert.deepEqual(seen, [[42, 1]]);
      assert.equal(instantiate(() => 91).exports.run(42), 91);
    });

    test("memory starts at one page and cannot grow beyond two pages", () => {
      const { memory } = instantiate().exports;
      assert.equal(memory.buffer.byteLength, pageBytes);
      assert.equal(memory.grow(1), 1);
      assert.equal(memory.buffer.byteLength, 2 * pageBytes);
      assert.throws(() => memory.grow(1), RangeError);
    });

    test("oob traps even after memory reaches its maximum size", () => {
      const { memory, oob, run } = instantiate().exports;
      assert.throws(() => oob(), WebAssembly.RuntimeError);
      memory.grow(1);
      assert.throws(() => oob(), WebAssembly.RuntimeError);
      assert.equal(run(42), 43);
    });

    test("grow_huge returns minus one and leaves memory unchanged", () => {
      const { memory, grow_huge } = instantiate().exports;
      assert.equal(grow_huge(), -1);
      assert.equal(memory.buffer.byteLength, pageBytes);
    });

    test("C header embeds the same usable Wasm bytes and length", () => {
      const header = readFileSync(headerPath, "utf8");
      const array = header.match(/const unsigned char probe_wasm\[\]\s*=\s*\{([^}]+)\}/s);
      assert.ok(array, "Missing probe_wasm byte array");
      const embedded = Buffer.from(Array.from(array[1].matchAll(/0x([0-9a-f]{2})/gi), (m) => parseInt(m[1], 16)));
      assert.deepEqual(embedded, bytes);
      const length = header.match(/probe_wasm_len\s*=\s*(\d+)/);
      assert.ok(length, "Missing probe_wasm_len");
      assert.equal(Number(length[1]), bytes.length);
      assert.equal(WebAssembly.validate(embedded), true);
    });

    async function verifyNonReturningExport(exportName, expectsHostCalls) {
      const sharedCalls = new SharedArrayBuffer(Int32Array.BYTES_PER_ELEMENT);
      const calls = new Int32Array(sharedCalls);
      const worker = new Worker(new URL(import.meta.url), {
        workerData: { bytes, exportName, calls: sharedCalls },
      });
      let timeout;
      let observation;
      try {
        await new Promise((resolve, reject) => {
          // 启动超时与观察窗口分开，避免把未启动的 Worker 误认为死循环。
          timeout = setTimeout(() => reject(new Error(`${exportName} worker failed to start`)), 5000);
          worker.on("error", reject);
          worker.on("exit", (code) => reject(new Error(`${exportName} returned early (exit ${code})`)));
          worker.on("message", (message) => {
            if (message.state !== "entered") {
              reject(new Error(`${exportName} unexpectedly returned ${message.result}`));
              return;
            }
            clearTimeout(timeout);
            observation = setTimeout(resolve, 100);
          });
        });
        const callCount = Atomics.load(calls, 0);
        if (expectsHostCalls) {
          assert.ok(callCount > 1, `${exportName} did not repeatedly call host_add`);
        } else {
          assert.equal(callCount, 0);
        }
      } finally {
        clearTimeout(timeout);
        clearTimeout(observation);
        await worker.terminate();
      }
    }

    test("spin_pure keeps running without host calls until its Worker is terminated", async () => {
      await verifyNonReturningExport("spin_pure", false);
    });

    test("spin_calls keeps calling host_add until its Worker is terminated", async () => {
      await verifyNonReturningExport("spin_calls", true);
    });
  }
}

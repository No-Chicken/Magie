"""Run the existing bulk-memory probe using disposable fixtures."""
from pathlib import Path
import subprocess
import sys
root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root / "tinyrt-sdk/tools"))
from package import build_wasm_package
from make_bulk_fixture import module
out = Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
for name, length in (("empty", 0), ("bulk", 1048576)):
    package = out / (name + ".trpk")
    package.write_bytes(build_wasm_package(module(length), b"", app_id="review.bulk", title="Bulk probe", version=1, abi_version=1, permissions=0, memory_pages=16, budget=100))
    subprocess.run([sys.argv[1], str(package), "inspect-only"], check=True, timeout=10)

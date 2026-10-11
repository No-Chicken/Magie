"""Run the existing signed bulk-memory probe using disposable development fixtures."""
from pathlib import Path
import subprocess
import sys
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root / "tinyrt-sdk/tools"))
from package import build_wasm_package, development_key
from make_bulk_fixture import module
out = Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
key = development_key()
public = out / "development-public.bin"
public.write_bytes(key.public_key().public_bytes(Encoding.X962, PublicFormat.UncompressedPoint))
for name, length in (("empty", 0), ("bulk", 1048576)):
    package = out / (name + ".trpk")
    package.write_bytes(build_wasm_package(module(length), b"", app_id="review.bulk", title="Bulk probe", version=1, abi_version=1, permissions=0, memory_pages=16, budget=100, key_id=1, private_key=key))
    subprocess.run([sys.argv[1], str(package), str(public), "inspect-only"], check=True, timeout=10)

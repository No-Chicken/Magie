"""Load the SDK's shared EEDB debug bridge protocol."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tinyrt-sdk/protocol'))
import debug_bridge

sys.modules[__name__] = debug_bridge

"""Use the shared EEOT codec and transports shipped with TinyRT SDK."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tinyrt-sdk/protocol'))
import eeot

sys.modules[__name__] = eeot

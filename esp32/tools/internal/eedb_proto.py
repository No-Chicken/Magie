"""Magie EEDB commands on top of the SDK's shared debug bridge protocol."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tinyrt-sdk/protocol'))
from debug_bridge import *  # Re-export the SDK protocol API.

CRASHLOG = 0x04
HIL_PUBLIC_CHALLENGE = 0x05
NOT_FOUND = 7

"""Locations of the reference material: the decompiled game and its Def XML."""

import os
from pathlib import Path

REFERENCE_ROOT = Path(os.environ.get("RWSIM_REFERENCE", Path.home() / "rimworld-reference" / "1.7.9833"))
DECOMPILE_ROOT = REFERENCE_ROOT / "Assembly-CSharp"
DATA_ROOT = REFERENCE_ROOT / "Data"

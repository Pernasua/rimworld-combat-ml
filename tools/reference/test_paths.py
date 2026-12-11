"""A fresh checkout should look for game data under the current user's home."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class ReferencePathsTest(unittest.TestCase):
    def test_pack_builder_respects_home_and_explicit_reference(self):
        with tempfile.TemporaryDirectory() as folder:
            home = Path(folder) / "game user"
            home.mkdir()
            env = dict(os.environ, HOME=str(home))
            env.pop("RWSIM_REFERENCE", None)
            for override in (None, home / "custom build"):
                if override:
                    env["RWSIM_REFERENCE"] = str(override)
                root = override or home / "rimworld-reference" / "1.7.9833"
                with self.subTest(root=root):
                    result = subprocess.run([sys.executable, "-m", "tools.defs.build_pack"],
                                            env=env, capture_output=True, text=True)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(f"{root} has no Data folder", result.stderr)

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "scripts" / "tests" / "host" / "test_audio_guard.cpp"


class AudioGuardHostTests(unittest.TestCase):
    def test_afe_fetch_guard_and_input_pacer(self):
        compiler = (
            os.environ.get("CXX")
            or shutil.which("g++")
            or shutil.which("clang++")
            or shutil.which("c++")
        )
        if not compiler:
            self.skipTest("no host C++ compiler found (set CXX)")

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ("test_audio_guard.exe" if os.name == "nt" else "test_audio_guard")
            compile_cmd = [
                compiler,
                "-std=c++17",
                "-pthread",
                "-I",
                str(ROOT / "main" / "audio"),
                str(SOURCE),
                "-o",
                str(exe),
            ]
            built = subprocess.run(
                compile_cmd, capture_output=True, text=True, timeout=120
            )
            self.assertEqual(
                built.returncode,
                0,
                f"compile failed:\n{' '.join(compile_cmd)}\n{built.stdout}\n{built.stderr}",
            )
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(
                ran.returncode,
                0,
                f"host test failed:\n{ran.stdout}\n{ran.stderr}",
            )
            self.assertIn("audio guard host tests passed", ran.stdout)


if __name__ == "__main__":
    unittest.main()

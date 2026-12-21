import importlib.util
import json
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "build_webflasher", ROOT / "scripts" / "build_webflasher.py"
)
WEB = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(WEB)

NVS_RANGE = (0x9000, 0xD000)


def write_artifacts(build_dir):
    for name, rel_path, _offset, _max_size in WEB.PARTS:
        path = build_dir / rel_path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(name.encode())


class WebFlasherBuildTest(unittest.TestCase):
    def test_manifest_matches_partition_layout_and_preserves_nvs(self):
        with tempfile.TemporaryDirectory() as directory:
            build_dir = Path(directory) / "build"
            out_dir = Path(directory) / "site"
            write_artifacts(build_dir)

            manifest = WEB.build_site(build_dir, out_dir, version="9.9.9")

            self.assertEqual(manifest["version"], "9.9.9")
            build = manifest["builds"][0]
            self.assertEqual(build["chipFamily"], "ESP32-S3")
            self.assertEqual(
                [(part["path"], part["offset"]) for part in build["parts"]],
                [
                    ("firmware/bootloader.bin", 0x0),
                    ("firmware/partition-table.bin", 0x8000),
                    ("firmware/ota-data-initial.bin", 0xD000),
                    ("firmware/xiaozhi.bin", 0x20000),
                    ("firmware/generated-assets.bin", 0x800000),
                ],
            )
            for part in build["parts"]:
                self.assertTrue((out_dir / part["path"]).is_file(), part["path"])
            self.assertTrue((out_dir / "index.html").is_file())
            on_disk = json.loads((out_dir / "manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(on_disk, manifest)

            # Flashed ranges must stay out of the NVS partition.
            for _name, rel_path, offset, _max_size in WEB.PARTS:
                size = (build_dir / rel_path).stat().st_size
                self.assertFalse(
                    offset < NVS_RANGE[1] and offset + size > NVS_RANGE[0],
                    f"{rel_path} overlaps NVS",
                )

    def test_missing_artifact_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            build_dir = Path(directory) / "build"
            write_artifacts(build_dir)
            (build_dir / "xiaozhi.bin").unlink()
            with self.assertRaises(FileNotFoundError):
                WEB.build_site(build_dir, Path(directory) / "site", version="9.9.9")


if __name__ == "__main__":
    unittest.main()

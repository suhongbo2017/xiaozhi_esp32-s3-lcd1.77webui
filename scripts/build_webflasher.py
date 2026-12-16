#!/usr/bin/env python3
"""Assemble the static GitHub Pages web flasher into an output directory."""

import argparse
import json
import re
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# (manifest file name, path under build/, flash offset, max size in bytes)
PARTS = [
    ("bootloader.bin", "bootloader/bootloader.bin", 0x0, 0x8000),
    ("partition-table.bin", "partition_table/partition-table.bin", 0x8000, 0x1000),
    ("ota-data-initial.bin", "ota_data_initial.bin", 0xD000, 0x2000),
    ("xiaozhi.bin", "xiaozhi.bin", 0x20000, 0x3F0000),
    ("generated-assets.bin", "generated_assets.bin", 0x800000, 8 * 1024 * 1024),
]

CHIP_FAMILY = "ESP32-S3"
FIRMWARE_NAME = "小智 ESP32-S3 LCD 1.77"


def read_version(root=ROOT):
    """Read set(PROJECT_VER "x.y.z") from the root CMakeLists.txt."""
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r'^set\(PROJECT_VER\s+"([^"]+)"\)', cmake, re.MULTILINE)
    if not match:
        raise ValueError("set(PROJECT_VER ...) not found in CMakeLists.txt")
    return match.group(1)


def build_site(build_dir, output_dir, root=ROOT, version=None):
    build_dir = Path(build_dir)
    output_dir = Path(output_dir)
    source = root / "webflasher"
    if not (source / "index.html").is_file():
        raise FileNotFoundError(f"missing static site source: {source / 'index.html'}")
    version = version or read_version(root)

    parts = []
    copied = []
    for name, rel_path, offset, max_size in PARTS:
        src = build_dir / rel_path
        if not src.is_file():
            raise FileNotFoundError(f"missing firmware artifact: {src}")
        size = src.stat().st_size
        if size > max_size:
            raise ValueError(
                f"{src} is {size} bytes, exceeds {max_size} bytes available at 0x{offset:x}"
            )
        copied.append((name, src, size))
        parts.append({"path": f"firmware/{name}", "offset": offset})

    if output_dir.exists():
        shutil.rmtree(output_dir)
    firmware_dir = output_dir / "firmware"
    firmware_dir.mkdir(parents=True)
    shutil.copy2(source / "index.html", output_dir / "index.html")
    for name, src, _ in copied:
        shutil.copy2(src, firmware_dir / name)

    manifest = {
        "name": FIRMWARE_NAME,
        "version": version,
        "new_install_prompt_erase": True,
        "new_install_improv_wait_time": 0,
        "builds": [
            {
                "chipFamily": CHIP_FAMILY,
                "improv": False,
                "parts": parts,
            }
        ],
    }
    (output_dir / "manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", default="build", help="ESP-IDF build directory")
    parser.add_argument("--output", default="dist/webflasher", help="output site directory")
    args = parser.parse_args()

    manifest = build_site(Path(args.build_dir), Path(args.output))
    print(f"web flasher site written to {args.output} (version {manifest['version']})")
    for part in manifest["builds"][0]["parts"]:
        print(f"  0x{part['offset']:06x}  {part['path']}")


if __name__ == "__main__":
    main()

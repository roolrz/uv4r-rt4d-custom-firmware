#!/usr/bin/env python3
"""Build and assemble a self-contained, version-matched DM-UV4R release."""
import argparse
import base64
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
APP_BASE = 0x08002800
APP_SIZE = 246 * 1024
SRAM_START = 0x20000000
SRAM_END = 0x2000C000


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def validate_app_bin(data: bytes, label: str, max_size: int = APP_SIZE) -> tuple[int, int]:
    if not 8 <= len(data) <= max_size:
        raise ValueError(f"{label}: invalid size {len(data)} (limit {max_size})")
    stack, reset = struct.unpack_from("<II", data, 0)
    if stack % 8 or not (SRAM_START < stack < SRAM_END):
        raise ValueError(f"{label}: invalid initial MSP 0x{stack:08X}")
    entry = reset & ~1
    if not (reset & 1) or not (APP_BASE <= entry < APP_BASE + len(data)):
        raise ValueError(f"{label}: invalid Thumb reset vector 0x{reset:08X}")
    return stack, reset


def detect_version() -> str:
    try:
        out = subprocess.check_output(
            ["git", "describe", "--tags", "--always", "--dirty"],
            cwd=ROOT, text=True, stderr=subprocess.DEVNULL
        ).strip()
        if out:
            return out
    except (OSError, subprocess.CalledProcessError):
        pass
    return "dev"


def run(cmd: list[str]) -> None:
    print("+", " ".join(cmd), flush=True)
    subprocess.run(cmd, cwd=ROOT, check=True)


def write_zip(source_dir: Path, archive_path: Path) -> None:
    archive_path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for path in sorted(source_dir.rglob("*")):
            if path.is_dir():
                continue
            rel = path.relative_to(source_dir.parent).as_posix()
            info = zipfile.ZipInfo(rel)
            info.compress_type = zipfile.ZIP_DEFLATED
            mode = os.stat(path).st_mode & 0o777
            info.external_attr = (mode & 0xFFFF) << 16
            zf.writestr(info, path.read_bytes())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default=None, help="release version string (default: git describe)")
    parser.add_argument("--output", type=Path, default=ROOT / "dist", help="output directory (default: dist/)")
    parser.add_argument("--skip-build", action="store_true", help="package existing firmware/dumper build artifacts")
    args = parser.parse_args()

    version = args.version or detect_version()
    if not args.skip_build:
        os.environ["FW_VERSION"] = version
        run(["make", "-C", "firmware", "all"])
        run(["make", "-C", "dumper-restorer", "all"])

    fw_bin_src = ROOT / "firmware/build/dmuv4r-dev-app.bin"
    fw_hex_src = ROOT / "firmware/build/dmuv4r-dev.hex"
    dump_bin_src = ROOT / "dumper-restorer/build/dmuv4r-dumper.bin"
    dump_hex_src = ROOT / "dumper-restorer/build/dmuv4r-dumper.hex"

    fw_bytes = fw_bin_src.read_bytes()
    if b'OK FW=' + version.encode() + b' HF=' not in fw_bytes:
        raise ValueError('Controller version differs from release tag. Rebuild with FW_VERSION=' + version)
    dump_bytes = dump_bin_src.read_bytes()
    fw_msp, fw_reset = validate_app_bin(fw_bytes, "dmuv4r-firmware.bin", APP_SIZE)
    dump_msp, dump_reset = validate_app_bin(dump_bytes, "dmuv4r-dumper.bin", 2048)

    built_at = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    stage_name = f"dmuv4r-{version}"
    stage = args.output / stage_name
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)

    # 1. Copy compiled custom firmware and dumper binaries
    (stage / "firmware").mkdir()
    (stage / "dumper").mkdir()
    (stage / "firmware/dmuv4r-firmware.bin").write_bytes(fw_bytes)
    shutil.copy2(fw_hex_src, stage / "firmware/dmuv4r-firmware.hex")
    (stage / "dumper/dmuv4r-dumper.bin").write_bytes(dump_bytes)
    shutil.copy2(dump_hex_src, stage / "dumper/dmuv4r-dumper.hex")

    # 2. Copy Web CPS static app + local Python bridge support files
    cps_dst = stage / "web-cps"
    cps_dst.mkdir()
    cps_files = (
        "index.html", "style.css", "i18n.js", "codeplug.js", "directory.js", "serial.js",
        "maintenance.js", "hf.js", "hf-wizard.js", "hf_local.py",
        "editing.js", "bulk.js", "workspace.js", "app.js", "local.js", "local.py",
        "reconnect.command", "README.md",
    )
    for name in cps_files:
        shutil.copy2(ROOT / "web-cps" / name, cps_dst / name)

    # Ship a regular file even on systems where Git checks out symlinks as text.
    shutil.copy2(ROOT / "hf685x/patches/hf-delta.js", cps_dst / "hf-delta.js")

    # Embed version-matched firmware and dumper in release-bundle.js so Web CPS works offline even on file://
    bundle = {
        "version": version,
        "builtAt": built_at,
        "firmware": {
            "name": f"dmuv4r-firmware-{version}.bin",
            "bytes": len(fw_bytes),
            "msp": f"0x{fw_msp:08X}",
            "reset": f"0x{fw_reset:08X}",
            "sha256": sha256_bytes(fw_bytes),
            "base64": base64.b64encode(fw_bytes).decode("ascii"),
        },
        "dumper": {
            "name": f"dmuv4r-dumper-{version}.bin",
            "bytes": len(dump_bytes),
            "msp": f"0x{dump_msp:08X}",
            "reset": f"0x{dump_reset:08X}",
            "sha256": sha256_bytes(dump_bytes),
            "base64": base64.b64encode(dump_bytes).decode("ascii"),
        },
    }
    (cps_dst / "release-bundle.js").write_text(
        "'use strict';\nwindow.RELEASE_BUNDLE = " + json.dumps(bundle, indent=2) + ";\n",
        encoding="utf-8",
    )
    html = (cps_dst / "index.html").read_text(encoding="utf-8")
    if 'release-bundle.js' not in html:
        html = html.replace(
            '<script src="app.js">',
            '<script src="release-bundle.js"></script><script src="app.js">',
        )
        (cps_dst / "index.html").write_text(html, encoding="utf-8")

    # Minimal Python helpers required by web-cps/local.py (plus console.py for hf trace diagnostics)
    for rel in (
        "firmware/tools/console.py",
        "firmware/tools/cps_check.py",
        "firmware/tools/flash.py",
        "firmware/tools/pl2303_macos.c",
        "dumper-restorer/tools/backup.py",
        "dumper-restorer/tools/firmware_image.py",
    ):
        dst = stage / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / rel, dst)

    # 3. Copy documentation, UI preview images & MITNC-1.0 license
    for rel in (
        "LICENSE", "README.md", "README_ZH.md", "docs/flash-layout.md",
        "firmware/README.md", "firmware/README_ZH.md", "dumper-restorer/README.md",
        "hf685x/README.md", "hf685x/README_ZH.md",
        # Keep the HF reader source-only. Never copy the build or capture tree.
        "hf685x/dumper/Makefile", "hf685x/dumper/dump.c", "hf685x/dumper/start.S",
        "hf685x/dumper/reader.ld", "hf685x/dumper/listen.py", "hf685x/dumper/receive.py",
        "hf685x/dumper/check.py", "hf685x/dumper/fixture.c", "hf685x/dumper/test_listen.py",
        "docs/images/ui-preview-en.png", "docs/images/ui-preview-zh.png",
    ):
        dst = stage / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / rel, dst)

    # 4. Write manifest & SHA256SUMS
    manifest = {
        "project": "DM-UV4R Custom Firmware & Web CPS",
        "license": "LicenseRef-MITNC-1.0",
        "version": version,
        "builtAt": built_at,
        "note": ("This release pairs Web CPS with the AT32 controller and Dumper. "
                 "Reconstructed HF6853 2.0.0.0 is a separate update distributed as a delta "
                 "against the user-supplied FM100B 1.2.0.32 BIN. No complete baseband image is included."),
        "artifacts": {
            "firmware/dmuv4r-firmware.bin": {"bytes": len(fw_bytes), "sha256": sha256_bytes(fw_bytes)},
            "firmware/dmuv4r-firmware.hex": {"bytes": (stage / "firmware/dmuv4r-firmware.hex").stat().st_size,
                                             "sha256": sha256_bytes((stage / "firmware/dmuv4r-firmware.hex").read_bytes())},
            "dumper/dmuv4r-dumper.bin": {"bytes": len(dump_bytes), "sha256": sha256_bytes(dump_bytes)},
            "dumper/dmuv4r-dumper.hex": {"bytes": (stage / "dumper/dmuv4r-dumper.hex").stat().st_size,
                                         "sha256": sha256_bytes((stage / "dumper/dmuv4r-dumper.hex").read_bytes())},
        },
    }
    for name in ("hf-delta.js", "hf.js", "hf-wizard.js", "hf_local.py"):
        data = (cps_dst / name).read_bytes()
        manifest["artifacts"]["web-cps/" + name] = {"bytes": len(data), "sha256": sha256_bytes(data)}
    (stage / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    sums = [f"{info['sha256']}  {path}" for path, info in manifest["artifacts"].items()]
    (stage / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n", encoding="utf-8")

    archive = args.output / f"{stage_name}.zip"
    write_zip(stage, archive)
    print(f"Release ready: {archive} ({archive.stat().st_size:,} bytes, SHA-256 {sha256_bytes(archive.read_bytes())})")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        print(f"release: {exc}", file=sys.stderr)
        sys.exit(1)

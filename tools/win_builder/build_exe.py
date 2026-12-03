#!/usr/bin/env python3
"""Package Saturn 4 Ultra CFW Builder into a standalone Windows .exe via PyInstaller.

Prerequisites (on Windows):
  pip install customtkinter pyinstaller

Usage (from repo root, after generating patches in build/win_patches):
  python tools/win_builder/build_exe.py --patches build/win_patches --out dist

Produces:
  dist/Saturn4Ultra-CFW-Builder.exe  (standalone single-file Windows GUI app)
"""

import argparse
import os
import shutil
import subprocess
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUILDER_DIR = os.path.join(REPO_ROOT, "tools", "win_builder")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--patches", default="build/win_patches", help="Directory containing manifest.json & *.sgpatch")
    ap.add_argument("--out", default="dist", help="Output directory for the .exe")
    ap.add_argument("--name", default="Saturn4Ultra-CFW-Builder", help="Executable base name")
    args = ap.parse_args()

    patches_dir = os.path.abspath(args.patches)
    manifest = os.path.join(patches_dir, "manifest.json")
    if not os.path.isfile(manifest):
        sys.exit(f"manifest.json not found in {patches_dir}. Run tools/build_release_patches.py on Linux/WSL first.")

    sep = ";" if os.name == "nt" else ":"
    cmd = [
        sys.executable, "-m", "PyInstaller",
        "--noconfirm",
        "--clean",
        "--onefile",
        "--windowed",
        "--name", args.name,
        "--distpath", os.path.abspath(args.out),
        "--workpath", os.path.join(REPO_ROOT, "build", "pyinstaller_work"),
        "--specpath", os.path.join(REPO_ROOT, "build", "pyinstaller_spec"),
        "--paths", os.path.join(REPO_ROOT, "tools"),
        "--paths", BUILDER_DIR,
        "--collect-all", "customtkinter",
        "--add-data", f"{patches_dir}{sep}patches",
        os.path.join(BUILDER_DIR, "app.py"),
    ]

    print("Running:", " ".join(cmd))
    subprocess.run(cmd, check=True)
    exe = os.path.join(os.path.abspath(args.out), args.name + (".exe" if os.name == "nt" else ""))
    if os.path.isfile(exe):
        print(f"\nBuilt standalone executable: {exe} ({os.path.getsize(exe):,} bytes)")


if __name__ == "__main__":
    main()

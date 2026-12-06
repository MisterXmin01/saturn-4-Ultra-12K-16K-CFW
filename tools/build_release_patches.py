#!/usr/bin/env python3
"""Generate verified SGPATCH1 binary delta patches for the Windows CFW Builder.

Runs `tools/build_mod.sh` for each unpacked stock target in `work/`, computes the
compact `.sgpatch` binary delta (`raw/customer.bin` -> `customer.ubifs`), copies
the WebGUI update bundle (`cfw_update_<target>.tar.gz`), writes `manifest.json`,
and performs a strict byte-for-byte round-trip verification using the exact
pure-Python builder (`tools/win_builder/core.py`) that ships inside the `.exe`.

Usage (on Linux / WSL):
  python3 tools/build_release_patches.py --release-tag v1.2.0 --release 1
  python3 tools/build_release_patches.py --release-tag dev-test --release 0

Output directory (default: `build/win_patches`):
  manifest.json
  s4u16k_revA.sgpatch
  s4u16k_revB.sgpatch
  s4u12k_revA.sgpatch
  s4u12k_revB.sgpatch
  cfw_update_<target>.tar.gz

None of the generated `.sgpatch` files contain copyrighted Elegoo binaries; they
require the user's own stock `ChituUpgrade.bin` fetched from their printer.
"""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS_DIR = os.path.join(REPO_ROOT, "tools")
sys.path.insert(0, TOOLS_DIR)

import delta  # noqa: E402
import targets  # noqa: E402
from win_builder import core  # noqa: E402


DEFAULT_WORK_CANDIDATES = [
    ("work/s4u16k_v159", "work/s4u16k_v1.5.9.bin"),
    ("work/s4u16k_v157B", "work/s4u16k_v1.5.7B.bin"),
    ("work/s4u12k_v153", "work/s4u12k_v1.5.3.bin"),
    ("work/s4u12k_v154B", "work/s4u12k_v1.5.4B.bin"),
]


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(262144)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def md5_file(path: str) -> str:
    h = hashlib.md5()
    with open(path, "rb") as f:
        while True:
            b = f.read(262144)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def find_stock_bin(work_dir: str, stock_md5: str, hint_bin: str | None = None) -> str | None:
    """Locate the original stock .bin file matching stock_md5 for full round-trip test."""
    candidates = []
    if hint_bin:
        candidates.append(os.path.join(REPO_ROOT, hint_bin))
    work_root = os.path.join(REPO_ROOT, "work")
    if os.path.isdir(work_root):
        for name in sorted(os.listdir(work_root)):
            if name.endswith(".bin"):
                candidates.append(os.path.join(work_root, name))
    seen = set()
    for c in candidates:
        c = os.path.abspath(c)
        if c in seen or not os.path.isfile(c):
            continue
        seen.add(c)
        if md5_file(c) == stock_md5:
            return c
    return None


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--release-tag", default="v1.2.0", help="Release tag/prefix for build names (e.g. v1.2.0)")
    ap.add_argument("--out-dir", default="build/win_patches", help="Output directory for patches and manifest.json")
    ap.add_argument("--release", type=int, choices=(0, 1), default=1,
                    help="1 = use mods/release/shadow (public release), 0 = use mods/customer/mod/shadow (dev)")
    ap.add_argument("--default-password-hint", default="Set in public release (change in WebGUI after first login)",
                    help="Non-secret note displayed to users in the Windows builder after flashing")
    ap.add_argument("--preset", type=int, default=6, help="LZMA compression preset for .sgpatch (0-9, default 6)")
    ap.add_argument("--targets", nargs="*", help="Optional subset of target IDs to build (default: all unpacked in work/)")
    args = ap.parse_args()

    out_dir = os.path.join(REPO_ROOT, args.out_dir) if not os.path.isabs(args.out_dir) else args.out_dir
    os.makedirs(out_dir, exist_ok=True)

    ver_path = os.path.join(REPO_ROOT, "mods", "customer", "mod", "VERSION")
    cfw_version = open(ver_path, encoding="utf-8").read().strip() if os.path.isfile(ver_path) else args.release_tag

    # Discover unpacked stock trees in work/
    found_trees = []
    for wrel, hint_bin in DEFAULT_WORK_CANDIDATES:
        wpath = os.path.join(REPO_ROOT, wrel)
        if not os.path.isdir(os.path.join(wpath, "fs", "customer")):
            continue
        t = targets.detect_target(wpath)
        if args.targets and t["id"] not in args.targets:
            continue
        found_trees.append((wrel, wpath, hint_bin, t))

    if not found_trees:
        sys.exit("No unpacked stock firmware trees found in work/. Run tools/unpack.py first.")

    manifest_targets = []
    safe_tag = "".join(c if c.isalnum() or c in "._-" else "_" for c in args.release_tag)

    for wrel, wpath, hint_bin, t in found_trees:
        tid = t["id"]
        build_name = f"rel_{safe_tag}_{tid}_normal"
        print(f"\n================ Building {tid} ({t['label']}) ================")
        env = dict(os.environ, WORK=wrel, VARIANT="normal", RELEASE=str(args.release))
        subprocess.run(
            ["bash", os.path.join(REPO_ROOT, "tools", "build_mod.sh"), build_name],
            cwd=REPO_ROOT,
            env=env,
            check=True,
        )

        stock_cust_path = os.path.join(wpath, "raw", "customer.bin")
        mod_cust_path = os.path.join(REPO_ROOT, "build", "mod", build_name, "customer.ubifs")
        out_bin_path = os.path.join(REPO_ROOT, "out", build_name, "ChituUpgrade.bin")
        web_tgz_path = os.path.join(REPO_ROOT, "out", build_name, f"cfw_update_{tid}.tar.gz")

        stock_cust = open(stock_cust_path, "rb").read()
        mod_cust = open(mod_cust_path, "rb").read()

        t0 = time.monotonic()
        patch_bytes = delta.create_bytes(stock_cust, mod_cust, preset=args.preset)
        patch_name = f"{tid}.sgpatch"
        patch_path = os.path.join(out_dir, patch_name)
        with open(patch_path, "wb") as f:
            f.write(patch_bytes)
        dt = time.monotonic() - t0
        print(f"Delta patch: {patch_name} = {len(patch_bytes):,} bytes ({len(patch_bytes)/1024:.1f} KB) in {dt:.2f} s")

        web_tgz_dest = None
        if os.path.isfile(web_tgz_path):
            web_tgz_dest = f"cfw_update_{tid}.tar.gz"
            shutil.copy2(web_tgz_path, os.path.join(out_dir, web_tgz_dest))

        # Find full stock .bin to record exact stock SHA-256 and run full round-trip verification
        stock_bin_path = find_stock_bin(wpath, t["stock_md5"], hint_bin)
        if not stock_bin_path:
            sys.exit(f"Stock .bin for {tid} (MD5 {t['stock_md5']}) not found in work/ — needed for stock SHA-256 & verification")

        entry = {
            "target_id": tid,
            "label": t["label"],
            "model": t["model"],
            "revision": t["revision"],
            "board": t["board_name"],
            "stock_version": t["fw_version"],
            "has_heater": bool(t["has_heater"]),
            "stock_size": t["stock_size"],
            "stock_md5": t["stock_md5"],
            "stock_sha256": sha256_file(stock_bin_path),
            "stock_customer_sha256": hashlib.sha256(stock_cust).hexdigest(),
            "mod_customer_sha256": hashlib.sha256(mod_cust).hexdigest(),
            "build": build_name,
            "patch_file": patch_name,
            "patch_size": len(patch_bytes),
            "patch_sha256": hashlib.sha256(patch_bytes).hexdigest(),
            "webgui_update_file": web_tgz_dest,
            "out_bin_size": os.path.getsize(out_bin_path),
            "out_bin_md5": md5_file(out_bin_path),
            "out_bin_sha256": sha256_file(out_bin_path),
        }

        # Strict end-to-end round-trip verification via pure-Python win_builder/core.py!
        with tempfile.TemporaryDirectory(prefix=f"rt_{tid}_") as td:
            rt_out = os.path.join(td, "ChituUpgrade.bin")
            res = core.build_cfw_image(stock_bin_path, rt_out, entry, out_dir)
            assert res["md5"] == entry["out_bin_md5"]
            assert res["sha256"] == entry["out_bin_sha256"]
            assert open(rt_out, "rb").read() == open(out_bin_path, "rb").read()
        print(f"ROUND-TRIP PASS ({tid}): pure-Python builder output is 100% byte-for-byte identical (MD5 {entry['out_bin_md5']})")

        manifest_targets.append(entry)

    manifest = {
        "schema_version": 1,
        "release_tag": args.release_tag,
        "cfw_version": cfw_version,
        "built_utc": time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime()),
        "release_mode": args.release,
        "default_password_hint": args.default_password_hint,
        "targets": manifest_targets,
    }
    manifest_path = os.path.join(out_dir, "manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")

    total_patch_kb = sum(e["patch_size"] for e in manifest_targets) / 1024.0
    print(f"\n=== ALL {len(manifest_targets)} TARGETS VERIFIED PASS ===")
    print(f"Manifest: {manifest_path}")
    print(f"Total delta patches size: {total_patch_kb:.1f} KB ({total_patch_kb/1024:.2f} MB)")


if __name__ == "__main__":
    main()

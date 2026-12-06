#!/usr/bin/env python3
"""Target registry and automatic firmware/board detection for Saturn 4 Ultra CFW.

Identifies an unpacked stock firmware tree (<work_dir>) by cross-checking:
  1. SHA-256 of <work_dir>/fs/customer/resources/chitu
  2. source_md5 and source_size in <work_dir>/manifest.json
  3. #upgrade_bin_version and cbd_board_name in <work_dir>/script.txt

All five fields must agree on a single registered target; unknown or mismatched
trees fail loudly so an image can never be built with the wrong target settings.

Usage:
  python3 tools/targets.py list
  python3 tools/targets.py detect <work_dir> [--shell | --target-file | --json]
"""

import argparse
import hashlib
import json
import os
import re
import shlex
import sys

# Complete 4-target matrix (16K Rev A/B + 12K Rev A/B).
TARGETS = [
    {
        "id": "s4u16k_revA",
        "label": "Saturn 4 Ultra 16K Rev A (V1.5.9)",
        "model": "16K",
        "revision": "A",
        "fw_version": "V1.5.9",
        "board_name": "zhinengpai-3dbs009",
        "stock_md5": "2fa5c763a49e565b963ec0cf87704762",
        "stock_size": 80371736,
        "chitu_sha256": "e91bd45a4688c3435235214064d36be2c24e02dd6fd56c2532f0ed772333f318",
        "has_heater": 1,
        "cpu_patch": 1,
        "has_aa": 1,
        "has_multiexpo": 1,
        "cflag": "-DSGTAP_TARGET_S4U16K_REVA",
        "lcd_w": 15120,
        "lcd_h": 6230,
    },
    {
        "id": "s4u16k_revB",
        "label": "Saturn 4 Ultra 16K Rev B (V1.5.7B)",
        "model": "16K",
        "revision": "B",
        "fw_version": "V1.5.7B",
        "board_name": "zhinengpai-3dbs009s",
        "stock_md5": "769c9b1068e9c6d71318a1c49b72208d",
        "stock_size": 80371736,
        "chitu_sha256": "759ff9fcc18863d1f7569eacdd034859d0f291390176c89bbc48e17dcf8ea16b",
        "has_heater": 1,
        "cpu_patch": 1,
        "has_aa": 1,
        "has_multiexpo": 1,
        "cflag": "-DSGTAP_TARGET_S4U16K_REVB",
        "lcd_w": 15120,
        "lcd_h": 6230,
    },
    {
        "id": "s4u12k_revA",
        "label": "Saturn 4 Ultra 12K Rev A (V1.5.3)",
        "model": "12K",
        "revision": "A",
        "fw_version": "V1.5.3",
        "board_name": "zhinengpai-3ds006",
        "stock_md5": "4d4c681251e0639aa9abee708ccb9b5c",
        "stock_size": 86212632,
        "chitu_sha256": "3739edbc588d0cabe34ba29b901ce2fc56b34dec10e51c211d961639363a9c02",
        "has_heater": 0,
        "cpu_patch": 1,
        "has_aa": 1,
        "has_multiexpo": 1,
        "cflag": "-DSGTAP_TARGET_S4U12K_REVA",
        "lcd_w": 11520,
        "lcd_h": 5120,
    },
    {
        "id": "s4u12k_revB",
        "label": "Saturn 4 Ultra 12K Rev B (V1.5.4B)",
        "model": "12K",
        "revision": "B",
        "fw_version": "V1.5.4B",
        "board_name": "zhinengpai-3ds006s",
        "stock_md5": "aefc7970734a940e05863824bade1987",
        "stock_size": 86212632,
        "chitu_sha256": "c4e74ff8cb0ceb3ccdacdde03a910f0b6c349e6c67903ef93185919a237c1629",
        "has_heater": 0,
        "cpu_patch": 1,
        "has_aa": 1,
        "has_multiexpo": 1,
        "cflag": "-DSGTAP_TARGET_S4U12K_REVB",
        "lcd_w": 11520,
        "lcd_h": 5120,
    },
]

VER_RE = re.compile(r"^#upgrade_bin_version=(\S+)\s*$", re.M)
BOARD_RE = re.compile(r"^setenv\s+cbd_board_name\s+(\S+)\s*$", re.M)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def probe_work(work_dir):
    manifest_path = os.path.join(work_dir, "manifest.json")
    script_path = os.path.join(work_dir, "script.txt")
    chitu_path = os.path.join(work_dir, "fs", "customer", "resources", "chitu")
    for p in (manifest_path, script_path, chitu_path):
        if not os.path.isfile(p):
            sys.exit(f"targets.py: missing {p} (unpack stock firmware with --extract-fs first)")

    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)
    with open(script_path, "r", encoding="ascii", errors="replace") as f:
        script = f.read()

    m_ver = VER_RE.search(script)
    m_board = BOARD_RE.search(script)
    return {
        "fw_version": m_ver.group(1) if m_ver else "",
        "board_name": m_board.group(1) if m_board else "",
        "stock_md5": manifest.get("source_md5", ""),
        "stock_size": manifest.get("source_size", 0),
        "chitu_sha256": sha256_file(chitu_path),
    }


def detect_target(work_dir):
    found = probe_work(work_dir)
    keys = ("chitu_sha256", "stock_md5", "stock_size", "board_name", "fw_version")
    matches = [t for t in TARGETS if all(t[k] == found[k] for k in keys)]
    if len(matches) == 1:
        return matches[0]

    lines = [f"targets.py: unsupported or inconsistent firmware in '{work_dir}'"]
    for k in keys:
        lines.append(f"  found {k:14s}: {found[k]}")
    partial = [t for t in TARGETS if any(t[k] == found[k] for k in ("chitu_sha256", "stock_md5", "board_name"))]
    if partial:
        lines.append("  closest registered target(s) had mismatched fields:")
        for t in partial:
            diffs = [f"{k} expected {t[k]!r}" for k in keys if t[k] != found[k]]
            lines.append(f"    - {t['id']}: " + ", ".join(diffs))
    else:
        lines.append("  supported targets: " + ", ".join(f"{t['id']} ({t['fw_version']}, {t['board_name']})" for t in TARGETS))
    sys.exit("\n".join(lines))


def emit_shell(t):
    pairs = [
        ("TARGET_ID", t["id"]),
        ("TARGET_LABEL", t["label"]),
        ("TARGET_MODEL", t["model"]),
        ("TARGET_REV", t["revision"]),
        ("TARGET_FW_VERSION", t["fw_version"]),
        ("TARGET_BOARD", t["board_name"]),
        ("TARGET_STOCK_MD5", t["stock_md5"]),
        ("TARGET_STOCK_SIZE", str(t["stock_size"])),
        ("TARGET_HAS_HEATER", str(t["has_heater"])),
        ("TARGET_CPU_PATCH", str(t["cpu_patch"])),
        ("TARGET_HAS_AA", str(t["has_aa"])),
        ("TARGET_HAS_MULTIEXPO", str(t["has_multiexpo"])),
        ("TARGET_CFLAG", t["cflag"]),
        ("TARGET_LCD_W", str(t["lcd_w"])),
        ("TARGET_LCD_H", str(t["lcd_h"])),
    ]
    return "\n".join(f"{k}={shlex.quote(v)}" for k, v in pairs)


def emit_target_file(t):
    lines = [
        f"TARGET_ID={t['id']}",
        f"TARGET_LABEL={t['label']}",
        f"TARGET_MODEL={t['model']}",
        f"TARGET_REV={t['revision']}",
        f"TARGET_BOARD={t['board_name']}",
        f"STOCK_VERSION={t['fw_version']}",
        f"STOCK_MD5={t['stock_md5']}",
        f"STOCK_SIZE={t['stock_size']}",
        f"HAS_HEATER={t['has_heater']}",
        f"LCD_W={t['lcd_w']}",
        f"LCD_H={t['lcd_h']}",
    ]
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list", help="list registered printer/revision targets")
    p_det = sub.add_parser("detect", help="detect target from an unpacked work directory")
    p_det.add_argument("work_dir")
    fmt = p_det.add_mutually_exclusive_group()
    fmt.add_argument("--shell", action="store_true", help="print shell variable assignments")
    fmt.add_argument("--target-file", action="store_true", help="print KEY=VALUE metadata for /customer/mod/TARGET")
    fmt.add_argument("--json", action="store_true", help="print target metadata as JSON")
    args = ap.parse_args()

    if args.cmd == "list":
        print(f"{'id':<14} {'model':<5} {'rev':<4} {'fw':<8} {'board':<20} {'heater':<6} {'cpu':<4} {'aa':<3} {'mx':<3} {'lcd'}")
        for t in TARGETS:
            print(
                f"{t['id']:<14} {t['model']:<5} {t['revision']:<4} {t['fw_version']:<8} "
                f"{t['board_name']:<20} {t['has_heater']:<6} {t['cpu_patch']:<4} "
                f"{t['has_aa']:<3} {t['has_multiexpo']:<3} {t['lcd_w']}x{t['lcd_h']}"
            )
        return

    t = detect_target(args.work_dir)
    if args.shell:
        print(emit_shell(t))
    elif args.target_file:
        sys.stdout.write(emit_target_file(t))
    elif args.json:
        print(json.dumps(t, indent=2))
    else:
        print(
            f"{t['id']}: {t['label']} | board={t['board_name']} | "
            f"heater={t['has_heater']} cpu_patch={t['cpu_patch']} "
            f"aa={t['has_aa']} multiexpo={t['has_multiexpo']} lcd={t['lcd_w']}x{t['lcd_h']}"
        )


if __name__ == "__main__":
    main()

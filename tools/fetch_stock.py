#!/usr/bin/env python3
"""fetch_stock.py - Download the cached stock ChituUpgrade.bin directly from a Saturn 4 Ultra
over HTTP port 3030 (read-only, no login, works on stock firmware too).

Elegoo's stock app (`chitu`) serves the printer's filesystem read-only on port 3030. Any printer
that has ever run an OTA update keeps its official firmware image at:
    /media/mmcblk0p1/ChituUpgrade.bin

This script:
  1. Reads /customer/resources/chitu to identify your exact printer model & board revision.
  2. Downloads /media/mmcblk0p1/ChituUpgrade.bin into work/ (git-ignored) with progress display.
  3. Verifies the downloaded file's MD5 and size against tools/targets.py.

Nothing is written, installed, or changed on the printer.

Usage:
    python3 tools/fetch_stock.py <printer-ip> [output-file]
    python3 tools/fetch_stock.py <printer-ip> --check-only
"""

import argparse
import hashlib
import os
import sys
import time
import urllib.error
import urllib.request

# Import target registry from sibling tools/targets.py
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from targets import TARGETS  # noqa: E402

PORT = 3030
CHITU_PATH = "/customer/resources/chitu"
STOCK_IMG_PATH = "/media/mmcblk0p1/ChituUpgrade.bin"
BUILD_PATH = "/customer/mod/BUILD"


def make_url(ip, path):
    return f"http://{ip}:{PORT}{path}"


def fetch_small(ip, path, timeout=15):
    try:
        with urllib.request.urlopen(make_url(ip, path), timeout=timeout) as r:
            return r.read()
    except (urllib.error.URLError, OSError):
        return None


def hash_remote(ip, path, timeout=30):
    md5 = hashlib.md5()
    sha = hashlib.sha256()
    size = 0
    try:
        with urllib.request.urlopen(make_url(ip, path), timeout=timeout) as r:
            while True:
                chunk = r.read(1 << 16)
                if not chunk:
                    break
                md5.update(chunk)
                sha.update(chunk)
                size += len(chunk)
    except (urllib.error.URLError, OSError) as e:
        return None, None, 0, str(e)
    return md5.hexdigest(), sha.hexdigest(), size, None


def fmt_mb(n):
    return f"{n / (1024 * 1024):.1f} MB"


def download_file(ip, path, out_path, expected_size=0):
    part_path = out_path + ".part"
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    md5 = hashlib.md5()
    got = 0
    t0 = time.monotonic()
    last_print = 0.0
    try:
        with urllib.request.urlopen(make_url(ip, path), timeout=30) as r:
            cl = r.headers.get("Content-Length")
            total = int(cl) if cl and cl.isdigit() else expected_size
            with open(part_path, "wb") as f:
                while True:
                    chunk = r.read(1 << 16)
                    if not chunk:
                        break
                    f.write(chunk)
                    md5.update(chunk)
                    got += len(chunk)
                    now = time.monotonic()
                    if now - last_print >= 0.25:
                        last_print = now
                        elapsed = max(now - t0, 0.01)
                        spd = got / elapsed / (1024 * 1024)
                        if total > 0:
                            pct = min(100.0, 100.0 * got / total)
                            sys.stderr.write(f"\r  downloading: {fmt_mb(got)} / {fmt_mb(total)} ({pct:5.1f}%) · {spd:.2f} MB/s   ")
                        else:
                            sys.stderr.write(f"\r  downloading: {fmt_mb(got)} · {spd:.2f} MB/s   ")
                        sys.stderr.flush()
    except urllib.error.HTTPError as e:
        if os.path.exists(part_path):
            os.remove(part_path)
        return None, 0, e.code, str(e)
    except (urllib.error.URLError, OSError, KeyboardInterrupt) as e:
        if os.path.exists(part_path):
            os.remove(part_path)
        return None, 0, 0, str(e)

    elapsed = max(time.monotonic() - t0, 0.01)
    sys.stderr.write(f"\r  downloaded:  {fmt_mb(got)} in {elapsed:.1f} s ({got / elapsed / (1024 * 1024):.2f} MB/s)        \n")
    os.replace(part_path, out_path)
    return md5.hexdigest(), got, 200, None


def main():
    ap = argparse.ArgumentParser(description="Fetch cached stock ChituUpgrade.bin from a Saturn 4 Ultra over HTTP :3030 (read-only).")
    ap.add_argument("ip", help="Printer IP address on the local network (e.g. 192.168.1.50)")
    ap.add_argument("output", nargs="?", help="Output .bin path (default: work/<target>_<fw>.bin)")
    ap.add_argument("--check-only", action="store_true", help="Identify the printer and check if ChituUpgrade.bin exists without downloading it")
    args = ap.parse_args()

    print(f"Connecting to http://{args.ip}:{PORT}/ (read-only)...")
    c_md5, c_sha, c_sz, err = hash_remote(args.ip, CHITU_PATH)
    if err:
        sys.exit(f"ERROR: cannot reach {make_url(args.ip, CHITU_PATH)} ({err})\n"
                 "Make sure the printer is powered on, idle, and on the same local network.")

    mod_build = fetch_small(args.ip, BUILD_PATH, timeout=5)
    chitu_target = next((t for t in TARGETS if t["chitu_sha256"] == c_sha), None)

    print(f"  chitu size:   {c_sz:,} bytes")
    print(f"  chitu MD5:    {c_md5}")
    print(f"  chitu SHA256: {c_sha}")
    if mod_build:
        print(f"  CFW detected: {mod_build.decode('utf-8', 'replace').splitlines()[0]} (patched chitu is normal)")
    if chitu_target:
        print(f"  Target match: {chitu_target['id']} — {chitu_target['label']} (board={chitu_target['board_name']})")
    elif not mod_build:
        print("  Target match: NOT in tools/targets.py yet (different firmware version or board revision)")

    # Probe whether cached ChituUpgrade.bin exists on mmcblk0p1
    req = urllib.request.Request(make_url(args.ip, STOCK_IMG_PATH), method="HEAD")
    img_len = 0
    img_exists = False
    try:
        with urllib.request.urlopen(req, timeout=15) as r:
            cl = r.headers.get("Content-Length")
            img_len = int(cl) if cl and cl.isdigit() else 0
            img_exists = True
    except urllib.error.HTTPError as e:
        if e.code == 405:
            # Some minimal HTTP servers reject HEAD; fall back to a 1-byte GET probe
            try:
                with urllib.request.urlopen(make_url(args.ip, STOCK_IMG_PATH), timeout=15) as r:
                    cl = r.headers.get("Content-Length")
                    img_len = int(cl) if cl and cl.isdigit() else 0
                    r.read(16)
                    img_exists = True
            except (urllib.error.URLError, OSError):
                img_exists = False
        else:
            img_exists = False
    except (urllib.error.URLError, OSError):
        img_exists = False

    if not img_exists:
        print(f"\nCached stock image NOT found at {STOCK_IMG_PATH}.")
        print("This is normal on a brand-new printer that has never run a Wi-Fi OTA update.")
        print("What you can do:")
        print("  1. If an official OTA update is available on the printer's touchscreen, install it first —")
        print("     the printer will cache ChituUpgrade.bin at /media/mmcblk0p1/ChituUpgrade.bin.")
        print("  2. Otherwise, request the official firmware package from Elegoo Support for your exact")
        if chitu_target:
            print(f"     model/revision: {chitu_target['label']} (board {chitu_target['board_name']}, expected MD5 {chitu_target['stock_md5']}).")
        else:
            print("     model/revision, and run board-report/board_report_http.py to share your board details.")
        sys.exit(1)

    print(f"\nCached stock image found: {STOCK_IMG_PATH} ({img_len:,} bytes / {fmt_mb(img_len)})")
    if args.check_only:
        return

    out_path = args.output
    if not out_path:
        if chitu_target:
            out_path = os.path.join("work", f"{chitu_target['id']}_{chitu_target['fw_version']}.bin")
        else:
            out_path = os.path.join("work", f"stock_{args.ip.replace('.', '_')}.bin")

    print(f"Saving to: {out_path}")
    got_md5, got_sz, code, derr = download_file(args.ip, STOCK_IMG_PATH, out_path, expected_size=img_len)
    if derr:
        sys.exit(f"ERROR: download failed (HTTP {code}): {derr}")

    img_target = next((t for t in TARGETS if t["stock_md5"] == got_md5 and t["stock_size"] == got_sz), None)
    print(f"  saved size:   {got_sz:,} bytes")
    print(f"  saved MD5:    {got_md5}")

    if img_target:
        work_dir = f"work/{img_target['id']}"
        print(f"\nVERIFIED STOCK IMAGE: {img_target['id']} — {img_target['label']} (board={img_target['board_name']})")
        if chitu_target and chitu_target["id"] != img_target["id"]:
            print(f"WARNING: running chitu matched {chitu_target['id']}, but cached image matched {img_target['id']}!")
        print("\nNext steps:")
        print(f"  python3 tools/unpack.py {out_path} {work_dir} --extract-fs")
        print(f"  tools/mkshadow.sh {work_dir}")
        print(f"  WORK={work_dir} VARIANT=normal tools/build_mod.sh 1_mod_{img_target['id']}_normal")
    else:
        print("\nDownloaded image MD5/size is NOT yet in tools/targets.py.")
        print("Do NOT cross-flash another target's image. Run board-report/board_report_http.py")
        print("and inspect the unpacked firmware first:")
        print(f"  python3 tools/unpack.py {out_path} work/unknown --extract-fs")


if __name__ == "__main__":
    main()

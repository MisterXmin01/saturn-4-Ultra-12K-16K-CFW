#!/usr/bin/env python3
"""compare_live.py - compare a running printer with unpacked stock images (READ-ONLY).

On the printer (one telnet session via tools/tsh.py, root password only in env TPW):
  uploads a small shell script to /tmp (RAM), runs it, deletes it. The script only READS:
  /proc/version, /proc/cmdline, the U-Boot environment (fw_printenv, never fw_setenv), /proc/mtd,
  the UBI volume names, /proc/mounts, md5sum of the cached /media/mmcblk0p1/ChituUpgrade.bin and of
  every regular file on the UBIFS mounts (rootfs, miservice, customer, appconfigs, parameter),
  and the symlink list. No flash partition is read raw.
On the PC: compares that dump with each reference = an unpacked image dir in work/ (tools/unpack.py
  + ubireader_extract_files per volume, see docs/BUILDING.md):
  - U-Boot env vs the "set_config" setenv lines of the reference's script.txt (+ mtdparts suffix)
  - kernel build string (/proc/version) vs the reference kernel chunk (uImage + XZ)
  - cached ChituUpgrade.bin md5 vs tools/targets.py and the reference images
  - file md5s per volume: rootfs / miservice must match; customer differs where the mod is
    (mods/customer/**, /customer/mod, a CPU-patched chitu); appconfigs / parameter are settings
    (differences expected, listed only).

Usage:
  TPW=<password> python tools/compare_live.py <printer-ip>           # collect + compare
  python tools/compare_live.py --dump build/compare_live/<file>.txt   # compare a saved dump again
  options: --ref work/<dir> (repeatable; default: every work/*/ with manifest.json + fs/),
           --all (list every differing file, not the first 40 per volume)
Output: report on stdout and next to the dump in build/compare_live/ (git-ignored).
Stdlib only."""
import argparse, hashlib, json, lzma, os, re, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from targets import TARGETS  # noqa: E402

PRINTER_SCRIPT = r"""#!/bin/sh
# compare_live.py collector: READ-ONLY. Prints facts, changes nothing (deletes only itself).
sec() { echo "##SEC $1"; }
sec version; cat /proc/version
sec cmdline; cat /proc/cmdline
sec env; if [ -x /etc/fw_printenv ]; then /etc/fw_printenv 2>&1; else fw_printenv 2>&1; fi
sec mtd; cat /proc/mtd
sec ubi; for v in /sys/class/ubi/ubi*_*; do [ -f $v/name ] && echo "$(basename $v) $(cat $v/name)"; done
sec mounts; cat /proc/mounts
sec cached; f=/media/mmcblk0p1/ChituUpgrade.bin; if [ -f $f ]; then ls -l $f; md5sum $f; else echo none; fi
sec files
while read dev mp typ rest; do
  [ "$typ" = ubifs ] || continue
  echo "##MP $mp $dev"
  find "$mp" -xdev -type f 2>/dev/null | while read f; do md5sum "$f" 2>/dev/null; done
done < /proc/mounts
sec links
while read dev mp typ rest; do
  [ "$typ" = ubifs ] || continue
  find "$mp" -xdev -type l 2>/dev/null | while read l; do echo "$l -> $(readlink "$l")"; done
done < /proc/mounts
sec end
rm -f /tmp/sgcmp.sh
"""

# variables U-Boot / the app manage themselves: shown, never flagged
RUNTIME_VARS = {"UpgradeStatus", "UpgradeDone", "EMMCUpgradeEnable", "CurrentVersion", "UpgradeImage",
                "UsbUpgradeImage", "UpgradeDev", "chitu_factory_mode", "usb_folder"}
# U-Boot variables that are not in any update script but have a known, harmless origin
KNOWN_VARS = {
    "ethaddr": "U-Boot sets it from the chip ID ('env set -f ethaddr 66:66:68:..')",
    "ethact": "U-Boot network driver", "stdin": "U-Boot console", "stdout": "U-Boot console",
    "stderr": "U-Boot console", "fileaddr": "last file load (saved by the next saveenv)",
    "filesize": "last file load (saved by the next saveenv)", "mtddevname": "U-Boot mtdparts command",
    "mtddevnum": "U-Boot mtdparts command", "mtdids": "U-Boot default env", "partition": "U-Boot default env",
    "bootdelay": "1 on untouched printers too (docs/live_system.txt)", "shutdown_tip": "set by the app (chitu)",
    "user_partition_reset": "set by the app (chitu)",
    "ipaddr": "not in this U-Boot or app: most likely a factory programming leftover; only U-Boot network commands use it",
    "serverip": "as ipaddr", "netmask": "as ipaddr", "gatewayip": "as ipaddr", "dnsip": "as ipaddr",
    "Mstarbin": "SigmaStar factory tool stamp (not in this U-Boot or app)",
}
MTDPARTS_SUFFIX =",0x20000(KEY_CUST),0x60000(LOGO),0x500000(KERNEL),0x500000(RECOVERY),-(UBI)"


def collect(ip, out_path):
    if "TPW" not in os.environ:
        sys.exit("set TPW=<root password> in the environment of this one command")
    tmp = os.path.join(os.path.dirname(out_path), "sgcmp.sh")
    with open(tmp, "w", newline="\n") as f:
        f.write(PRINTER_SCRIPT)
    env = dict(os.environ, TPUT=f"{tmp}=/tmp/sgcmp.sh", TTIMEOUT=os.environ.get("TTIMEOUT", "600"))
    print(f"collecting from {ip} (read-only, a few minutes) ...", file=sys.stderr)
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "tsh.py"), ip, "sh /tmp/sgcmp.sh"],
                       env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")
    os.remove(tmp)
    if r.returncode != 0 or "##SEC end" not in r.stdout:
        sys.stderr.write(r.stderr[-2000:])
        sys.exit("collection failed or incomplete (no '##SEC end'); nothing compared")
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(r.stdout[r.stdout.index("##SEC version"):])
    print(f"dump saved: {os.path.relpath(out_path, ROOT)}", file=sys.stderr)


def parse_dump(text):
    sec, cur = {}, None
    for ln in text.splitlines():
        if ln.startswith("##SEC "):
            cur = ln[6:].strip(); sec[cur] = []
        elif cur:
            sec[cur].append(ln)
    env = {}
    for ln in sec.get("env", []):
        if "=" in ln:
            k, v = ln.split("=", 1); env[k] = v
    ubi = dict(ln.split(None, 1) for ln in sec.get("ubi", []) if len(ln.split(None, 1)) == 2)
    files, mp, vol = {}, None, None          # files[vol][relpath] = md5
    binds = {}                               # bind-mounted single files: path -> md5 (the mod's /etc/shadow, /config/hosts)
    vol_roots = {"/", "/config", "/customer", "/appconfigs", "/parameter"}
    for ln in sec.get("files", []):
        if ln.startswith("##MP "):
            _, mp, dev = ln.split(None, 2)
            vol = dev.split(":", 1)[1] if ":" in dev else ubi.get(os.path.basename(dev), dev)
            if mp not in vol_roots:
                vol = None                    # a file bind mount: recorded in binds below
                continue
            files.setdefault(vol, {}); continue
        m = re.match(r"([0-9a-f]{32})\s+(.*)$", ln)
        if m and vol is None and mp and m.group(2) == mp:
            binds[mp] = m.group(1)
            continue
        m = re.match(r"([0-9a-f]{32})\s+(.*)$", ln)
        if m and vol:
            p = m.group(2)
            rel = p[len(mp):] if mp != "/" else p[1:]
            files[vol][rel.lstrip("/")] = m.group(1)
    links = {ln.split(" -> ")[0] for ln in sec.get("links", []) if " -> " in ln}
    cached = [ln for ln in sec.get("cached", []) if ln.strip()]
    bound = set()                            # (volume, relpath) hidden under a bind mount
    for b in binds:
        if b.startswith("/config/"):
            bound.add(("miservice", b[len("/config/"):]))
        elif b.startswith("/customer/"):
            bound.add(("customer", b[len("/customer/"):]))
        else:
            bound.add(("rootfs", b.lstrip("/")))
    return {"sec": sec, "env": env, "files": files, "links": links, "cached": cached,
            "mounts": {vol for vol in files}, "bound": bound}


def md5_file(p):
    h = hashlib.md5()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def ref_files(vdir):
    out = {}
    for dp, _, fns in os.walk(vdir):
        for fn in fns:
            p = os.path.join(dp, fn)
            if not os.path.islink(p):
                out[os.path.relpath(p, vdir).replace(os.sep, "/")] = md5_file(p)
    return out


def script_env(script):
    """setenv NAME VALUE lines of the set_config section."""
    env, on = {}, False
    for ln in script.splitlines():
        if ln.startswith("# File Partition:"):
            on = "set_config" in ln
        elif on and ln.startswith("setenv "):
            parts = ln.split(None, 2)
            v = parts[2] if len(parts) > 2 else ""
            if v.startswith("'"):
                v = v[1:].rstrip()
                v = v[:-1] if v.endswith("'") else v
            env[parts[1]] = v
    return env


def kernel_version(raw):
    try:
        with open(raw, "rb") as f:
            d = f.read()
        x = d.find(b"\xfd7zXZ\x00")
        data = lzma.LZMADecompressor(format=lzma.FORMAT_XZ).decompress(d[x:], max_length=32 << 20)
        m = re.search(rb"Linux version [^\n\x00]+", data)
        return m.group(0).decode("ascii", "replace").strip() if m else None
    except Exception as e:  # noqa: BLE001
        return f"(not readable: {e})"


def mod_paths():
    base = os.path.join(ROOT, "mods", "customer")
    s = set()
    for dp, _, fns in os.walk(base):
        for fn in fns:
            s.add(os.path.relpath(os.path.join(dp, fn), base).replace(os.sep, "/"))
    return s


def compare(dump, refs, show_all):
    out = []
    w = out.append
    sec, penv = dump["sec"], dump["env"]
    w("== printer")
    w("kernel   " + " ".join(sec.get("version", ["?"])).strip())
    w("board    cbd_board_name=" + penv.get("cbd_board_name", "?") + "   CurrentVersion=" + penv.get("CurrentVersion", "?"))
    w("volumes  " + ", ".join(sorted(dump["files"])) + f"   ({sum(len(v) for v in dump['files'].values())} files)")
    known = {t["stock_md5"]: f"{t['id']} stock {t['fw_version']}" for t in TARGETS}
    for r in refs:
        m = json.load(open(os.path.join(r, "manifest.json")))
        known.setdefault(m.get("source_md5", ""), f"{os.path.basename(r)} ({m.get('source', '')})")
    cmd5 = next((ln.split()[0] for ln in dump["cached"] if re.match(r"[0-9a-f]{32}\s", ln)), None)
    w("cached   /media/mmcblk0p1/ChituUpgrade.bin: " + (f"md5 {cmd5} = {known.get(cmd5, 'UNKNOWN image')}" if cmd5 else "none"))
    mtd = penv.get("mtdparts", "")
    w("mtdparts " + ("ends with the stock layout" if mtd.endswith(MTDPARTS_SUFFIX) else f"DIFFERENT: {mtd or '(not set)'}"))
    mods = mod_paths()
    for r in refs:
        name = os.path.basename(r.rstrip("/\\"))
        script = open(os.path.join(r, "script.txt"), encoding="latin-1").read()
        ver = re.search(r"#upgrade_bin_version=(\S+)", script)
        senv = script_env(script)
        w("")
        w(f"== reference {name} ({ver.group(1) if ver else '?'}, board {senv.get('cbd_board_name', '?')})")
        if senv.get("cbd_board_name") and penv.get("cbd_board_name") and senv["cbd_board_name"] != penv["cbd_board_name"]:
            w("   NOTE: different board name -> this reference is for another board; differences below are expected")
        # U-Boot's old-style $(var) is expanded when the script runs setenv: compare expanded
        senv = {k: v.replace("$(mtdparts)", penv.get("mtdparts", "$(mtdparts)")) for k, v in senv.items()}
        diff_env = [k for k in senv if penv.get(k) != senv[k]]
        w(f"env      {len(senv) - len(diff_env)}/{len(senv)} set_config variables equal")
        for k in diff_env:
            w(f"   {k}:\n      printer   {penv.get(k, '(not set)')}\n      reference {senv[k]}")
        kv = kernel_version(os.path.join(r, "raw", "kernel.bin"))
        pv = " ".join(sec.get("version", [])).strip()
        w("kernel   " + ("same build" if kv and kv in pv else f"DIFFERENT\n      printer   {pv}\n      reference {kv}"))
        for vol in ("rootfs", "miservice", "customer", "appconfigs", "parameter"):
            vdir = os.path.join(r, "fs", vol)
            if not os.path.isdir(vdir):
                continue
            rf, pf = ref_files(vdir), dump["files"].get(vol)
            if pf is None:
                w(f"{vol:<10} not mounted on the printer"); continue
            if not pf:
                w(f"{vol:<10} " + ("IDENTICAL: empty volume (empty in the reference too)" if not rf
                                   else "no files listed by the printer (find -xdev failed?): not compared"))
                continue
            same = [p for p in rf if pf.get(p) == rf[p]]
            changed = [p for p in rf if p in pf and pf[p] != rf[p]]
            gone = [p for p in rf if p not in pf]
            new = [p for p in pf if p not in rf]
            bnd = {rel for v, rel in dump["bound"] if v == vol}
            if vol == "customer":
                exp = lambda p, b=bnd: p.startswith("mod/") or p in mods or p == "resources/chitu" or p in b
            elif vol in ("appconfigs", "parameter"):
                exp = lambda p: True
            else:
                exp = lambda p, b=bnd: p in b       # the mod bind-mounts a file over it (stock file untouched)
            # symlinks are lost when unpacking on Windows: a link on the printer is not "missing"
            gone = [p for p in gone if not any(lk.endswith("/" + p) for lk in dump["links"])]
            bad = [p for p in changed + gone + new if not exp(p)]
            state = "IDENTICAL" if not (changed or gone or new) else ("only expected differences" if not bad else "DIFFERS")
            w(f"{vol:<10} {state}: {len(same)} same, {len(changed)} changed, {len(gone)} missing on printer, {len(new)} only on printer")
            for label, lst in (("changed", changed), ("missing", gone), ("extra  ", new)):
                lst = sorted(lst, key=lambda p: (exp(p), p))
                for p in (lst if show_all else lst[:40]):
                    w(f"   {label} {p}{'   (expected: mod / settings)' if exp(p) else ''}")
                if not show_all and len(lst) > 40:
                    w(f"   ... {len(lst) - 40} more (--all)")
    ref_vars = set()
    for r in refs:
        ref_vars |= set(script_env(open(os.path.join(r, "script.txt"), encoding="latin-1").read()))
    other = sorted(k for k in penv if k not in RUNTIME_VARS and k not in ref_vars and k != "mtdparts")
    w("")
    w("== other U-Boot variables (not set by any reference script)")
    unknown = [k for k in other if k not in KNOWN_VARS]
    for k in other:
        if k in KNOWN_VARS:
            w(f"   {k}={penv[k]}   ({KNOWN_VARS[k]})")
    w("   UNEXPLAINED (typed by hand?): " + (", ".join(f"{k}={penv[k]}" for k in unknown) if unknown else "none"))
    w("   runtime (set by U-Boot / the app): " + ", ".join(f"{k}={penv[k]}" for k in sorted(RUNTIME_VARS) if k in penv))
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("ip", nargs="?")
    ap.add_argument("--dump")
    ap.add_argument("--ref", action="append")
    ap.add_argument("--all", action="store_true")
    a = ap.parse_args()
    if not a.ip and not a.dump:
        ap.error("give <printer-ip> or --dump FILE")
    refs = a.ref or sorted(os.path.join(ROOT, "work", d) for d in os.listdir(os.path.join(ROOT, "work"))
                           if os.path.isfile(os.path.join(ROOT, "work", d, "manifest.json"))
                           and os.path.isdir(os.path.join(ROOT, "work", d, "fs")))
    if not refs:
        sys.exit("no reference image in work/ (unpack one first)")
    if a.ip:
        od = os.path.join(ROOT, "build", "compare_live"); os.makedirs(od, exist_ok=True)
        a.dump = os.path.join(od, f"dump_{a.ip.replace(':', '_')}_{time.strftime('%Y%m%d_%H%M%S')}.txt")
        collect(a.ip, a.dump)
    rep = compare(parse_dump(open(a.dump, encoding="utf-8", errors="replace").read()), refs, a.all)
    sys.stdout.write(rep)
    rp = os.path.splitext(a.dump)[0] + "_report.txt"
    with open(rp, "w", encoding="utf-8", newline="\n") as f:
        f.write(rep)
    print(f"report saved: {os.path.relpath(rp, ROOT)}", file=sys.stderr)


if __name__ == "__main__":
    main()

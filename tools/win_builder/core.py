#!/usr/bin/env python3
"""Pure-Python core engine for the Saturn 4 Ultra CFW Builder.

Zero external dependencies (Python standard library + tools/delta.py only).
Handles:
  - SDCP LAN printer auto-discovery (UDP port 3000, M99999)
  - Read-only printer probing over HTTP :3030 (board/version/CFW detection)
  - Streaming download & checksum verification of cached stock ChituUpgrade.bin
  - Customer-volume-only binary delta patching (SGPATCH1) & exact repacking
  - UBIFS fmt_version=4 & superblock safety checks
  - Windows FAT32 USB drive detection + write & read-back MD5 verification
  - Read-only board report export for unsupported printer revisions
"""

import ctypes
import hashlib
import json
import os
import re
import socket
import struct
import sys
import time
import urllib.error
import urllib.request
import zlib

# Allow importing tools/delta.py whether run from repo root or PyInstaller bundle
_HERE = os.path.dirname(os.path.abspath(__file__))
_TOOLS_DIR = os.path.dirname(_HERE)
for _p in (_HERE, _TOOLS_DIR):
    if _p not in sys.path:
        sys.path.insert(0, _p)

import delta  # noqa: E402

HEADER_SIZE = 0x4000
CRC_LEN = 8
LEB_SIZE = 126976
SCRIPT_MAX = 4096
FOOTER_MAGIC = b"12345678"
UBIFS_MAGIC = b"\x31\x18\x10\x06"
SB_NODE = 6
PROTECTED_SECTIONS = {"cis", "set_partition", "ipl", "ipl_cust", "uboot", "set_config"}
ELEGOO_FW_URL = "https://wiki.elegoo.com/en/download-center/firmware/saturn"

FATLOAD_RE = re.compile(
    r"(fatload usb 0 0x[0-9a-fA-F]+ \$\(UpgradeImage\) )(0x[0-9a-fA-F]+) (0x[0-9a-fA-F]+)"
)
FATLOAD_PARSE_RE = re.compile(
    r"fatload usb 0 (0x[0-9a-fA-F]+) \$\(UpgradeImage\) (0x[0-9a-fA-F]+) (0x[0-9a-fA-F]+)"
)
PARTITION_RE = re.compile(r"^# File Partition: (\S+)")
BOARD_RE = re.compile(r"setenv\s+cbd_board_name\s+(\S+)")
VER_RE = re.compile(r"^#upgrade_bin_version=(\S+)", re.MULTILINE)


def resource_path(*parts: str) -> str:
    """Resolve bundled data paths both in PyInstaller onefile/onedir and from source."""
    base = getattr(sys, "_MEIPASS", os.path.dirname(os.path.abspath(__file__)))
    return os.path.join(base, *parts)


def default_patches_dir() -> str:
    """Locate the patches directory (bundled in exe or repo build/win_patches)."""
    candidates = [
        resource_path("patches"),
        os.path.join(os.path.dirname(_TOOLS_DIR), "build", "win_patches"),
        os.path.join(_HERE, "patches"),
    ]
    for c in candidates:
        if os.path.isfile(os.path.join(c, "manifest.json")):
            return c
    return candidates[0]


def load_manifest(patches_dir: str | None = None) -> tuple[dict, str]:
    pdir = patches_dir or default_patches_dir()
    mpath = os.path.join(pdir, "manifest.json")
    if not os.path.isfile(mpath):
        raise FileNotFoundError(
            f"Patch manifest not found at {mpath}. Build patches first with tools/build_release_patches.py."
        )
    with open(mpath, "r", encoding="utf-8") as f:
        return json.load(f), pdir


def local_manifest() -> dict:
    """Targets from tools/targets.py, for builds from your own customer.ubifs when no release
    patches are bundled. Stock images are identified by size + MD5 + script header (board, version)
    + chunk CRC32; there is no release patch, so a customer volume must be chosen."""
    import targets  # tools/targets.py (on sys.path above; PyInstaller: --paths tools)

    return {
        "release_tag": "local",
        "local_only": True,
        "targets": [
            {
                "target_id": t["id"],
                "label": t["label"],
                "board": t["board_name"],
                "stock_version": t["fw_version"],
                "stock_md5": t["stock_md5"],
                "stock_size": t["stock_size"],
                "build": "local",
            }
            for t in targets.TARGETS
        ],
    }


def _sha_ok(entry: dict, key: str, value: str) -> bool:
    """sha256 fields exist only in release manifests; md5 + size are always checked."""
    return entry.get(key) in (None, value)


def discover_printers(timeout: float = 2.5) -> list[dict]:
    """Broadcast SDCP M99999 on UDP port 3000 to discover Elegoo printers on the LAN."""
    found: dict[str, dict] = {}
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        sock.settimeout(0.35)
        sock.bind(("", 0))
        # Send twice in case of Wi-Fi UDP packet loss
        for _ in range(2):
            try:
                sock.sendto(b"M99999", ("255.255.255.255", 3000))
            except OSError:
                pass
            end = time.monotonic() + timeout / 2.0
            while time.monotonic() < end:
                try:
                    data, addr = sock.recvfrom(4096)
                except socket.timeout:
                    break
                except OSError:
                    break
                try:
                    msg = json.loads(data.decode("utf-8", "replace"))
                    d = msg.get("Data") or {}
                    ip = d.get("MainboardIP") or addr[0]
                    if ip:
                        found[ip] = {
                            "ip": ip,
                            "name": d.get("MachineName") or d.get("Name") or "Elegoo Printer",
                            "fw": d.get("FirmwareVersion") or "",
                            "mainboard_id": d.get("MainboardID") or "",
                            "brand": d.get("BrandName") or "ELEGOO",
                        }
                except Exception:
                    continue
    finally:
        sock.close()
    return sorted(found.values(), key=lambda x: x["ip"])


def _http_get_prefix(url: str, max_bytes: int, timeout: float = 6.0) -> tuple[bytes, int | None]:
    """Read up to max_bytes from an HTTP URL (works even if server ignores Range)."""
    req = urllib.request.Request(url, headers={"User-Agent": "Saturn4CFWBuilder/1.0"})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        cl = resp.headers.get("Content-Length")
        total = int(cl) if cl and cl.isdigit() else None
        buf = bytearray()
        while len(buf) < max_bytes:
            chunk = resp.read(min(8192, max_bytes - len(buf)))
            if not chunk:
                break
            buf.extend(chunk)
        return bytes(buf), total


def _http_get_text(url: str, timeout: float = 4.0) -> str | None:
    try:
        data, _ = _http_get_prefix(url, 16384, timeout=timeout)
        return data.decode("utf-8", "replace")
    except Exception:
        return None


def parse_script_header(data: bytes) -> tuple[str, str, str]:
    """Extract (script_text, board_name, upgrade_version) from first 16 KB of ChituUpgrade.bin."""
    header = data[:HEADER_SIZE]
    end = header.find(b"%")
    if end < 0:
        raise ValueError("Invalid ChituUpgrade.bin: no U-Boot script '%' marker in header")
    nl = header.find(b"\n", end)
    script_bytes = header[: nl + 1 if nl >= 0 else end + 1]
    if header[len(script_bytes):].strip(b"\xff"):
        raise ValueError("Invalid ChituUpgrade.bin: unexpected data after script in header")
    script = script_bytes.decode("ascii", "strict")
    bm = BOARD_RE.search(script)
    vm = VER_RE.search(script)
    return script, (bm.group(1) if bm else ""), (vm.group(1) if vm else "")


def parse_fw_version(ver: str) -> tuple[int, ...] | None:
    """Parse version strings like 'V1.5.4B' or '1.5.9' into a comparable integer tuple."""
    nums = re.findall(r"\d+", ver or "")
    return tuple(int(x) for x in nums) if nums else None


def find_board_target(board: str, manifest: dict | None) -> dict | None:
    """Return the manifest target matching `board` (ignoring firmware version), if any."""
    if not manifest or not board:
        return None
    for t in manifest.get("targets", []):
        if t.get("board") == board:
            return t
    return None


def classify_fw_mismatch(detected_ver: str, expected_ver: str) -> str:
    """Classify version mismatch on a known board: 'older', 'newer', or 'different'."""
    dv = parse_fw_version(detected_ver)
    ev = parse_fw_version(expected_ver)
    if dv and ev:
        if dv < ev:
            return "older"
        if dv > ev:
            return "newer"
    return "different"


def probe_printer(ip: str, manifest: dict | None = None, timeout: float = 6.0) -> dict:
    """Read-only probe of a printer at `ip` on port 3030."""
    ip = ip.strip()
    if not ip:
        raise ValueError("Please enter a printer IP address.")
    base = f"http://{ip}:3030"

    info: dict = {
        "ip": ip,
        "reachable": False,
        "has_stock_cache": False,
        "stock_size": None,
        "board": "",
        "stock_version": "",
        "cfw_installed": False,
        "cfw_build": "",
        "cfw_target": "",
        "matched_target": None,
        "board_target": None,
        "fw_mismatch": "",
        "sdcp_name": "",
        "sdcp_fw": "",
        "error": "",
    }

    # Try quick SDCP UDP unicast probe to the printer IP (optional enrichment)
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.settimeout(0.8)
        s.sendto(b"M99999", (ip, 3000))
        d, _ = s.recvfrom(4096)
        s.close()
        m = json.loads(d.decode("utf-8", "replace")).get("Data") or {}
        info["sdcp_name"] = m.get("MachineName") or ""
        info["sdcp_fw"] = m.get("FirmwareVersion") or ""
    except Exception:
        pass

    # Probe cached stock ChituUpgrade.bin header (first 16 KB only — fast & read-only)
    stock_url = f"{base}/media/mmcblk0p1/ChituUpgrade.bin"
    try:
        hdr_bytes, total_size = _http_get_prefix(stock_url, HEADER_SIZE, timeout=timeout)
        info["reachable"] = True
        info["has_stock_cache"] = True
        info["stock_size"] = total_size
        try:
            _, board, ver = parse_script_header(hdr_bytes)
            info["board"] = board
            info["stock_version"] = ver
        except Exception as e:
            info["error"] = f"Cached ChituUpgrade.bin header invalid: {e}"
    except urllib.error.HTTPError as e:
        info["reachable"] = True
        info["error"] = f"Printer responded (HTTP {e.code}), but cached stock image /media/mmcblk0p1/ChituUpgrade.bin was not found."
    except Exception as e:
        raise ConnectionError(f"Could not connect to {ip}:3030 ({e})") from e

    # Check if CFW is already installed
    target_txt = _http_get_text(f"{base}/customer/mod/TARGET", timeout=2.5)
    build_txt = _http_get_text(f"{base}/customer/mod/BUILD", timeout=2.5)
    if target_txt or build_txt:
        info["cfw_installed"] = True
        if build_txt:
            info["cfw_build"] = build_txt.splitlines()[0].strip()
        if target_txt:
            for line in target_txt.splitlines():
                if line.startswith("TARGET_ID="):
                    info["cfw_target"] = line.split("=", 1)[1].strip()

    # Match against manifest targets (preliminary match by board + stock_version + size;
    # full MD5+SHA-256 verification happens after download)
    if manifest and info["board"]:
        info["board_target"] = find_board_target(info["board"], manifest)
        if info["stock_version"]:
            for t in manifest.get("targets", []):
                if (
                    t["board"] == info["board"]
                    and t["stock_version"] == info["stock_version"]
                    and (info["stock_size"] is None or info["stock_size"] == t["stock_size"])
                ):
                    info["matched_target"] = t
                    break
        if info["matched_target"] is None and info["board_target"] is not None:
            info["fw_mismatch"] = classify_fw_mismatch(
                info["stock_version"], info["board_target"]["stock_version"]
            )

    return info


def fetch_stock_firmware(
    ip: str,
    dest_path: str,
    progress_cb=None,
    cancel_check=None,
    timeout: float = 15.0,
) -> dict:
    """Download /media/mmcblk0p1/ChituUpgrade.bin from the printer and return hashes."""
    url = f"http://{ip.strip()}:3030/media/mmcblk0p1/ChituUpgrade.bin"
    os.makedirs(os.path.dirname(os.path.abspath(dest_path)), exist_ok=True)
    part_path = dest_path + ".part"

    md5 = hashlib.md5()
    sha256 = hashlib.sha256()
    got = 0
    t0 = time.monotonic()

    req = urllib.request.Request(url, headers={"User-Agent": "Saturn4CFWBuilder/1.0"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            cl = resp.headers.get("Content-Length")
            total = int(cl) if cl and cl.isdigit() else 0
            with open(part_path, "wb") as f:
                while True:
                    if cancel_check and cancel_check():
                        raise InterruptedError("Download cancelled by user.")
                    chunk = resp.read(65536)
                    if not chunk:
                        break
                    f.write(chunk)
                    md5.update(chunk)
                    sha256.update(chunk)
                    got += len(chunk)
                    if progress_cb:
                        dt = max(0.05, time.monotonic() - t0)
                        mbps = (got / (1024 * 1024)) / dt
                        frac = (got / total) if total > 0 else 0.0
                        progress_cb(
                            frac,
                            f"Downloading stock firmware... {got / (1024*1024):.1f} / "
                            f"{total / (1024*1024):.1f} MB ({mbps:.1f} MB/s)"
                            if total > 0
                            else f"Downloading stock firmware... {got / (1024*1024):.1f} MB",
                        )
        if total and got != total:
            raise IOError(f"Incomplete download: got {got:,} of {total:,} bytes")
        os.replace(part_path, dest_path)
    except Exception:
        try:
            if os.path.exists(part_path):
                os.remove(part_path)
        except OSError:
            pass
        raise

    return {
        "path": dest_path,
        "size": got,
        "md5": md5.hexdigest(),
        "sha256": sha256.hexdigest(),
    }


def hash_file(path: str, progress_cb=None, label: str = "Verifying checksum...") -> dict:
    size = os.path.getsize(path)
    md5 = hashlib.md5()
    sha256 = hashlib.sha256()
    done = 0
    with open(path, "rb") as f:
        while True:
            chunk = f.read(262144)
            if not chunk:
                break
            md5.update(chunk)
            sha256.update(chunk)
            done += len(chunk)
            if progress_cb and size > 0:
                progress_cb(done / size, label)
    return {"path": path, "size": size, "md5": md5.hexdigest(), "sha256": sha256.hexdigest()}


def identify_stock_file(stock_path: str, manifest: dict, progress_cb=None) -> dict:
    """Verify a local stock ChituUpgrade.bin and strictly match it to a manifest target."""
    if not os.path.isfile(stock_path):
        raise FileNotFoundError(f"Stock file not found: {stock_path}")
    with open(stock_path, "rb") as f:
        hdr = f.read(HEADER_SIZE)
    _, board, ver = parse_script_header(hdr)
    h = hash_file(stock_path, progress_cb=progress_cb, label="Verifying stock firmware checksums...")

    matched = None
    for t in manifest.get("targets", []):
        if (
            t["stock_md5"] == h["md5"]
            and _sha_ok(t, "stock_sha256", h["sha256"])
            and t["stock_size"] == h["size"]
        ):
            matched = t
            break

    board_target = find_board_target(board, manifest)
    fw_mismatch = ""
    if matched is None and board_target is not None:
        fw_mismatch = classify_fw_mismatch(ver, board_target["stock_version"])

    return {
        "path": stock_path,
        "size": h["size"],
        "md5": h["md5"],
        "sha256": h["sha256"],
        "board": board,
        "stock_version": ver,
        "matched_target": matched,
        "board_target": board_target,
        "fw_mismatch": fw_mismatch,
    }


# ---------- Pure-Python SigmaStar/Chitu container unpack & customer-only pack ----------

def _align(n: int, a: int) -> int:
    return (n + a - 1) // a * a


def _hex_like(old_token: str, value: int) -> str:
    s = "%x" % value
    return "0x" + (s.upper() if old_token[2:] != old_token[2:].lower() else s)


def _replace_size_tokens(line: str, old_size: int, new_size: int) -> str:
    def sub(m):
        tok = m.group(0)
        return _hex_like(tok, new_size) if int(tok, 16) == old_size else tok

    return re.sub(r"0x[0-9a-fA-F]+", sub, line)


def _split_sections(lines: list[str]) -> list[tuple[str | None, list[str]]]:
    sections: list[tuple[str | None, list[str]]] = [(None, [])]
    for line in lines:
        m = PARTITION_RE.match(line)
        if m:
            sections.append((m.group(1).removesuffix(".es"), []))
        sections[-1][1].append(line)
    return sections


def _parse_chunks(script: str) -> list[dict]:
    chunks = []
    section = None
    for lineno, line in enumerate(script.splitlines()):
        m = PARTITION_RE.match(line)
        if m:
            section = m.group(1).removesuffix(".es")
            continue
        m = FATLOAD_PARSE_RE.search(line)
        if m:
            chunks.append({
                "section": section,
                "load_addr": m.group(1),
                "size": int(m.group(2), 16),
                "offset": int(m.group(3), 16),
                "script_line": lineno,
            })
    counts: dict[str | None, int] = {}
    for c in chunks:
        counts[c["section"]] = counts.get(c["section"], 0) + 1
    seen: dict[str | None, int] = {}
    for c in chunks:
        s = c["section"]
        if counts[s] > 1:
            c["name"] = f"{s}_{seen.get(s, 0)}"
            seen[s] = seen.get(s, 0) + 1
        else:
            c["name"] = s
    return chunks


def _verify_ubifs_superblock(ubifs_bytes: bytes, max_vol_bytes: int) -> dict:
    if len(ubifs_bytes) < 4096 or ubifs_bytes[:4] != UBIFS_MAGIC:
        raise ValueError("Generated customer volume is not a valid UBIFS image")
    if len(ubifs_bytes) % LEB_SIZE != 0:
        raise ValueError(f"UBIFS size {len(ubifs_bytes)} is not a multiple of LEB size {LEB_SIZE}")
    if len(ubifs_bytes) > max_vol_bytes:
        raise ValueError(f"UBIFS size {len(ubifs_bytes):#x} exceeds UBI volume limit {max_vol_bytes:#x}")
    magic, _crc, _sqnum, _len, node_type = struct.unpack_from("<IIQIB", ubifs_bytes, 0)
    if node_type != SB_NODE:
        raise ValueError("UBIFS superblock node missing at offset 0")
    (
        _kh, _kf, _flags, min_io, leb_size, leb_cnt, max_leb_cnt,
        _bud, _log, _lpt, _orph, _jh, _fan, _lsave, fmt_version, default_compr,
    ) = struct.unpack_from("<2xBBIIIIIQIIIIIIIH", ubifs_bytes, 24)
    if fmt_version != 4:
        raise ValueError(f"Unsafe UBIFS fmt_version={fmt_version} (kernel 4.9 requires fmt_version=4)")
    if min_io != 2048 or leb_size != LEB_SIZE:
        raise ValueError(f"Unexpected UBIFS geometry: min_io={min_io}, leb_size={leb_size}")
    return {
        "fmt_version": fmt_version,
        "leb_cnt": leb_cnt,
        "max_leb_cnt": max_leb_cnt,
        "default_compr": default_compr,
    }


SYSTEM_SECTIONS = ("kernel", "rootfs")          # opt-in only (allow_system=True)
REPLACEABLE = ("customer",) + SYSTEM_SECTIONS
UIMAGE_MAGIC = 0x27051956
RECOVERY_LINE_RE = re.compile(r"^\s*nand (erase\.part|write\.e \S+) RECOVERY\b")


def check_uimage(kernel: bytes, max_len: int) -> dict:
    """Legacy uImage sanity check: magic, header CRC, data CRC, fits the stock KERNEL read size."""
    if len(kernel) < 64:
        raise ValueError("Kernel file is too small to be a uImage")
    magic, hcrc, _time, size, _load, _ep, dcrc = struct.unpack_from(">IIIIIII", kernel, 0)
    if magic != UIMAGE_MAGIC:
        raise ValueError("Kernel file is not a legacy uImage (magic 0x27051956)")
    hdr = bytearray(kernel[:64])
    hdr[4:8] = b"\0\0\0\0"
    if zlib.crc32(bytes(hdr)) != hcrc:
        raise ValueError("Kernel uImage header CRC mismatch")
    if 64 + size > len(kernel):
        raise ValueError("Kernel uImage is truncated")
    if zlib.crc32(kernel[64:64 + size]) != dcrc:
        raise ValueError("Kernel uImage data CRC mismatch")
    if 64 + size > max_len:
        raise ValueError(
            f"Kernel uImage ({64 + size:#x} bytes) is larger than the stock KERNEL read size {max_len:#x}: "
            "bootcmd (U-Boot env, locked) would cut it off"
        )
    return {"image_size": 64 + size, "name": kernel[32:64].split(b"\0")[0].decode("ascii", "replace")}


def repack_sections(stock_bytes: bytes, replacements: dict, allow_system: bool = False) -> bytes:
    """Repack ChituUpgrade.bin with ONLY the sections in `replacements` ({name: payload bytes}).

    customer is always allowed; kernel / rootfs only with allow_system=True. CIS, IPL, IPL_CUST,
    U-Boot, the partition layout and the U-Boot env (set_config) are never written. A new kernel is
    padded to the stock size (bootcmd reads a fixed length) and RECOVERY keeps the stock kernel,
    so U-Boot's bootcmd falls back to it when the new uImage fails its checksum.
    For {"customer": x} the result is byte-identical to tools/pack.py --only customer.
    """
    names = list(replacements)
    if not names:
        raise ValueError("Nothing to replace")
    for n in names:
        if n not in REPLACEABLE:
            raise ValueError(f"Refusing to replace section '{n}' (allowed: {', '.join(REPLACEABLE)})")
        if n in SYSTEM_SECTIONS and not allow_system:
            raise ValueError(f"'{n}' is outside the customer volume: enable the system-partition option first")

    script, _, _ = parse_script_header(stock_bytes)
    chunks = _parse_chunks(script)
    creates = dict(re.findall(r"ubi create (\S+) (0x[0-9a-fA-F]+)", script))
    end_last = max(c["offset"] + c["size"] for c in chunks)
    if stock_bytes.find(FOOTER_MAGIC, end_last) < 0:
        raise ValueError("Stock firmware footer magic not found")
    alignment = 0x1000

    payloads = {}
    sel = {}
    for n in names:
        cs = [c for c in chunks if c["section"] == n and c["name"] == n]
        if len(cs) != 1:
            raise ValueError(f"Stock firmware script does not contain a unique '{n}' chunk")
        c = cs[0]
        blob = stock_bytes[c["offset"]: c["offset"] + c["size"]]
        orig_payload, trailer = blob[:-CRC_LEN], blob[-CRC_LEN:]
        if trailer.decode("ascii", "replace") != "%08x" % zlib.crc32(orig_payload):
            raise ValueError(f"Stock firmware '{n}' chunk CRC32 mismatch (corrupt stock file)")
        c["payload_size"] = len(orig_payload)
        data = bytes(replacements[n])
        if n == "kernel":
            check_uimage(data, c["payload_size"])
            if len(data) > c["payload_size"]:
                data = data[:c["payload_size"]]           # only padding beyond the uImage is cut
            data = data + b"\xff" * (c["payload_size"] - len(data))
        else:
            if n not in creates:
                raise ValueError(f"Stock script missing 'ubi create {n}' size declaration")
            _verify_ubifs_superblock(data, int(creates[n], 16))
        payloads[n] = data
        sel[n] = c

    lines = script.split("\n")
    trailing_newline = lines[-1] == ""
    if trailing_newline:
        lines = lines[:-1]
    sections = _split_sections(lines)
    end_line = sections[-1][1][-1]
    new_sections = [s for s in sections if s[0] is None or s[0] in replacements]
    if any(s[0] in PROTECTED_SECTIONS for s in new_sections):
        raise RuntimeError("Safety abort: boot-critical section leaked into output")
    if new_sections[-1][1][-1] != end_line:
        new_sections.append(("__end__", [end_line]))

    # layout: chunks in stock order, packed after the 0x4000 header
    layout = {}
    off = HEADER_SIZE
    for n in sorted(names, key=lambda k: sel[k]["offset"]):
        size = len(payloads[n]) + CRC_LEN
        layout[n] = (off, size)
        off = _align(off + size, alignment)
    data_end = off

    out_lines: list[str] = []
    for sec_name, sec_lines in new_sections:
        if sec_name not in replacements:
            out_lines.extend(sec_lines)
            continue
        c = sel[sec_name]
        new_off, new_size = layout[sec_name]
        nl = list(sec_lines)
        if sec_name == "kernel":
            nl = [l for l in nl if not RECOVERY_LINE_RE.match(l)]
            if any("RECOVERY" in l for l in nl):
                raise RuntimeError("Safety abort: unexpected RECOVERY line left in the kernel section")
        idx = next(
            i for i, l in enumerate(nl)
            if FATLOAD_RE.search(l) and int(FATLOAD_RE.search(l).group(3), 16) == c["offset"]
        )
        m = FATLOAD_RE.search(nl[idx])
        assert m is not None
        nl[idx] = (
            nl[idx][:m.start()] + m.group(1) + _hex_like(m.group(2), new_size) + " "
            + _hex_like(m.group(3), new_off) + nl[idx][m.end():]
        )
        if len(payloads[sec_name]) != c["payload_size"]:
            j = idx + 1
            while j < len(nl) and not FATLOAD_RE.search(nl[j]):
                nl[j] = _replace_size_tokens(nl[j], c["size"], new_size)
                nl[j] = _replace_size_tokens(nl[j], c["payload_size"], len(payloads[sec_name]))
                j += 1
        out_lines.extend(nl)

    new_script = ("\n".join(out_lines) + ("\n" if trailing_newline else "")).encode("ascii")
    if len(new_script) >= SCRIPT_MAX:
        raise ValueError(f"Output U-Boot script too large ({len(new_script)} bytes)")
    if b"%" not in new_script:
        raise ValueError("Output U-Boot script missing '%' terminator")
    for bad in (b"setenv", b"saveenv", b"mtdparts", b"ubi create", b"nand erase.part UBI", b"writecis"):
        if bad in new_script:
            raise RuntimeError(f"Safety abort: '{bad.decode()}' in the output script")

    out = bytearray(b"\xff" * data_end)
    out[:len(new_script)] = new_script
    for n, (o, sz) in layout.items():
        out[o:o + sz] = payloads[n] + (b"%08x" % zlib.crc32(payloads[n]))
    return bytes(out[:data_end]) + FOOTER_MAGIC + new_script[:16]


def repack_customer_only(stock_bytes: bytes, new_customer_ubifs: bytes) -> bytes:
    """Repack ChituUpgrade.bin replacing ONLY the `customer` partition section.

    Matches `tools/pack.py --only customer --replace customer=...` byte-for-byte.
    Never includes CIS, IPL, IPL_CUST, U-Boot, partition layout, kernel, or rootfs.
    """
    return repack_sections(stock_bytes, {"customer": new_customer_ubifs}, allow_system=False)


def build_cfw_image(
    stock_path: str,
    out_path: str,
    target_entry: dict,
    patches_dir: str,
    progress_cb=None,
    customer_path: str | None = None,
    kernel_path: str | None = None,
    rootfs_path: str | None = None,
    allow_system: bool = False,
) -> dict:
    """Build and strictly verify a CFW ChituUpgrade.bin from stock_path.

    Default: customer volume from the bundled release patch, checked against the release manifest.
    customer_path: use this customer.ubifs instead (a local "next step" build, e.g. from
    tools/build_volume.py); it is checked structurally (UBIFS superblock, volume size).
    kernel_path / rootfs_path: opt-in system partitions, only with allow_system=True
    (see repack_sections: boot chain, layout and env are never written).
    """
    if (kernel_path or rootfs_path) and not allow_system:
        raise ValueError("Kernel / rootfs files given but the system-partition option is off")
    custom = bool(customer_path or kernel_path or rootfs_path)
    if progress_cb:
        progress_cb(0.05, "Reading stock firmware image...")
    stock_bytes = open(stock_path, "rb").read()

    if len(stock_bytes) != target_entry["stock_size"]:
        raise ValueError(
            f"Stock image size mismatch: expected {target_entry['stock_size']:,}, got {len(stock_bytes):,}"
        )
    stock_md5 = hashlib.md5(stock_bytes).hexdigest()
    stock_sha = hashlib.sha256(stock_bytes).hexdigest()
    if stock_md5 != target_entry["stock_md5"] or not _sha_ok(target_entry, "stock_sha256", stock_sha):
        raise ValueError(
            f"Stock image checksum does not match {target_entry['target_id']} ({target_entry['label']}). "
            "Refusing to build to prevent cross-flashing."
        )

    if progress_cb:
        progress_cb(0.15, "Extracting stock customer volume & verifying CRC...")
    script, board, ver = parse_script_header(stock_bytes)
    if board != target_entry["board"] or ver != target_entry["stock_version"]:
        raise ValueError(
            f"Stock header mismatch: found {board}/{ver}, expected {target_entry['board']}/{target_entry['stock_version']}"
        )
    chunks = _parse_chunks(script)
    cust = next((c for c in chunks if c["section"] == "customer" and c["name"] == "customer"), None)
    if cust is None:
        raise ValueError("No 'customer' chunk found in stock image")
    cust_blob = stock_bytes[cust["offset"]: cust["offset"] + cust["size"]]
    raw_customer, trailer = cust_blob[:-CRC_LEN], cust_blob[-CRC_LEN:]
    if trailer.decode("ascii", "replace") != "%08x" % zlib.crc32(raw_customer):
        raise ValueError("Stock 'customer' chunk CRC32 failed")
    if not _sha_ok(target_entry, "stock_customer_sha256", hashlib.sha256(raw_customer).hexdigest()):
        raise ValueError("Stock 'customer' volume SHA-256 mismatch")
    if not customer_path and not target_entry.get("patch_file"):
        raise ValueError("No release patch for this target: choose your own customer.ubifs (Advanced)")

    if customer_path:
        if progress_cb:
            progress_cb(0.30, f"Loading local customer volume {os.path.basename(customer_path)}...")
        mod_customer = open(customer_path, "rb").read()
    else:
        mod_customer = _release_customer(raw_customer, target_entry, patches_dir, progress_cb)

    parts = {"customer": mod_customer}
    for name, path in (("kernel", kernel_path), ("rootfs", rootfs_path)):
        if path:
            parts[name] = open(path, "rb").read()
    if progress_cb:
        progress_cb(0.80, "Packing " + " + ".join(parts) + " into ChituUpgrade.bin...")
    out_bytes = repack_sections(stock_bytes, parts, allow_system=allow_system)

    if progress_cb:
        progress_cb(0.92, "Verifying final ChituUpgrade.bin MD5 & SHA-256...")
    out_md5 = hashlib.md5(out_bytes).hexdigest()
    out_sha = hashlib.sha256(out_bytes).hexdigest()
    if not custom and (out_md5 != target_entry["out_bin_md5"] or out_sha != target_entry["out_bin_sha256"]):
        raise ValueError(
            f"Final ChituUpgrade.bin verification failed!\n"
            f"Expected MD5 {target_entry['out_bin_md5']}, got {out_md5}."
        )
    if custom and repack_sections(stock_bytes, parts, allow_system=allow_system) != out_bytes:
        raise ValueError("Repack is not deterministic (internal error)")

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    tmp_path = out_path + ".tmp"
    with open(tmp_path, "wb") as f:
        f.write(out_bytes)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp_path, out_path)

    if progress_cb:
        progress_cb(1.0, f"CFW image verified OK (MD5 {out_md5})")
    return {
        "path": out_path,
        "size": len(out_bytes),
        "md5": out_md5,
        "sha256": out_sha,
        "target_id": target_entry["target_id"],
        "label": target_entry["label"],
        "build": "custom" if custom else target_entry["build"],
        "sections": list(parts),
    }


def _release_customer(raw_customer: bytes, target_entry: dict, patches_dir: str, progress_cb=None) -> bytes:
    """customer.ubifs of the bundled release: stock customer volume + SGPATCH1 delta, sha256-checked."""
    if progress_cb:
        progress_cb(0.25, f"Loading binary delta patch ({target_entry['patch_file']})...")
    patch_path = os.path.join(patches_dir, target_entry["patch_file"])
    patch_bytes = open(patch_path, "rb").read()
    if hashlib.sha256(patch_bytes).hexdigest() != target_entry["patch_sha256"]:
        raise ValueError("Bundled CFW patch integrity check failed (corrupt installation)")

    def _delta_cb(frac: float, msg: str):
        if progress_cb:
            progress_cb(0.30 + 0.45 * frac, msg)

    mod_customer = delta.apply_bytes(raw_customer, patch_bytes, progress_cb=_delta_cb)
    if hashlib.sha256(mod_customer).hexdigest() != target_entry["mod_customer_sha256"]:
        raise ValueError("Generated customer.ubifs SHA-256 does not match release manifest")
    return mod_customer


# ---------- Windows FAT32 USB detection & read-back MD5 verified copy ----------

def list_fat32_usb_drives() -> list[dict]:
    """Return removable FAT32 drives on Windows (empty list on non-Windows)."""
    if sys.platform != "win32":
        return []
    drives = []
    k32 = ctypes.windll.kernel32
    mask = k32.GetLogicalDrives()
    for i in range(26):
        if not (mask & (1 << i)):
            continue
        root = f"{chr(65 + i)}:\\"
        dtype = k32.GetDriveTypeW(root)
        if dtype != 2:  # DRIVE_REMOVABLE
            continue
        vol_buf = ctypes.create_unicode_buffer(261)
        fs_buf = ctypes.create_unicode_buffer(261)
        ok = k32.GetVolumeInformationW(
            root, vol_buf, 261, None, None, None, fs_buf, 261
        )
        if not ok:
            continue
        fs_name = fs_buf.value.upper()
        free_avail = ctypes.c_ulonglong(0)
        total_b = ctypes.c_ulonglong(0)
        k32.GetDiskFreeSpaceExW(
            root, ctypes.byref(free_avail), ctypes.byref(total_b), None
        )
        drives.append({
            "root": root,
            "label": vol_buf.value or "USB Drive",
            "fs": fs_name,
            "is_fat32": fs_name == "FAT32",
            "free_bytes": free_avail.value,
            "total_bytes": total_b.value,
        })
    return drives


def copy_to_usb_and_verify(
    src_path: str,
    drive_root: str,
    expected_md5: str,
    progress_cb=None,
) -> dict:
    """Copy ChituUpgrade.bin to USB root, fsync, and read back from USB to verify MD5."""
    dest = os.path.join(drive_root, "ChituUpgrade.bin")
    total = os.path.getsize(src_path)

    # Check free space on destination drive
    if sys.platform == "win32":
        free_avail = ctypes.c_ulonglong(0)
        if ctypes.windll.kernel32.GetDiskFreeSpaceExW(
            drive_root, ctypes.byref(free_avail), None, None
        ):
            existing = os.path.getsize(dest) if os.path.exists(dest) else 0
            if free_avail.value + existing < total + 4 * 1024 * 1024:
                raise IOError("Not enough free space on the selected USB stick.")

    copied = 0
    with open(src_path, "rb") as fin, open(dest, "wb") as fout:
        while True:
            chunk = fin.read(262144)
            if not chunk:
                break
            fout.write(chunk)
            copied += len(chunk)
            if progress_cb and total > 0:
                progress_cb(0.5 * (copied / total), f"Writing to {dest}... {copied/(1024*1024):.1f} MB")
        fout.flush()
        os.fsync(fout.fileno())

    # Read back from USB to guarantee no silent USB corruption (U-Boot crccheck is a no-op!)
    md5 = hashlib.md5()
    checked = 0
    with open(dest, "rb") as f:
        while True:
            chunk = f.read(262144)
            if not chunk:
                break
            md5.update(chunk)
            checked += len(chunk)
            if progress_cb and total > 0:
                progress_cb(0.5 + 0.5 * (checked / total), f"Verifying MD5 on USB stick... {checked/(1024*1024):.1f} MB")

    actual_md5 = md5.hexdigest()
    if checked != total or actual_md5 != expected_md5:
        raise IOError(
            f"USB verification FAILED! Expected MD5 {expected_md5}, read back {actual_md5}. "
            "Do NOT flash this USB stick — try another FAT32 USB drive."
        )
    if progress_cb:
        progress_cb(1.0, f"USB stick verified OK (MD5 {actual_md5})")
    return {"dest": dest, "size": checked, "md5": actual_md5}


def save_board_report(ip: str, out_path: str, progress_cb=None) -> str:
    """Collect a read-only board/firmware report for an unsupported printer revision."""
    base = f"http://{ip.strip()}:3030"
    lines = [
        "=== Saturn 4 Ultra Read-Only Board Report ===",
        f"Printer IP: {ip.strip()}",
        f"Collected:  {time.strftime('%Y-%m-%d %H:%M:%S UTC', time.gmtime())}",
        "",
    ]
    if progress_cb:
        progress_cb(0.2, "Reading U-Boot upgrade script header...")
    try:
        hdr, sz = _http_get_prefix(f"{base}/media/mmcblk0p1/ChituUpgrade.bin", HEADER_SIZE, timeout=8.0)
        script, board, ver = parse_script_header(hdr)
        lines += [
            f"Cached ChituUpgrade.bin size: {sz}",
            f"cbd_board_name:               {board}",
            f"#upgrade_bin_version:         {ver}",
            "",
            "--- script.txt ---",
            script.rstrip(),
            "",
        ]
    except Exception as e:
        lines.append(f"ChituUpgrade.bin probe error: {e}\n")

    if progress_cb:
        progress_cb(0.6, "Hashing /customer/resources/chitu...")
    try:
        req = urllib.request.Request(f"{base}/customer/resources/chitu")
        with urllib.request.urlopen(req, timeout=15.0) as resp:
            chitu_bytes = resp.read()
        lines += [
            f"chitu size:   {len(chitu_bytes)}",
            f"chitu MD5:    {hashlib.md5(chitu_bytes).hexdigest()}",
            f"chitu SHA256: {hashlib.sha256(chitu_bytes).hexdigest()}",
            "",
        ]
    except Exception as e:
        lines.append(f"chitu read error: {e}\n")

    for label, path in [
        ("TARGET", "/customer/mod/TARGET"),
        ("BUILD", "/customer/mod/BUILD"),
        ("app0.sh", "/customer/app0.sh"),
        ("modules_stage1.sh", "/customer/modules_stage1.sh"),
    ]:
        txt = _http_get_text(base + path, timeout=4.0)
        if txt is not None:
            lines += [f"--- {label} ({path}) ---", txt.rstrip(), ""]

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    if progress_cb:
        progress_cb(1.0, f"Saved board report to {out_path}")
    return out_path


def dump_unsupported_firmware(
    ip: str,
    out_dir: str,
    board: str = "",
    stock_version: str = "",
    progress_cb=None,
    cancel_check=None,
) -> dict:
    """Read-only dump of cached stock ChituUpgrade.bin + board report for porting new revisions."""
    os.makedirs(out_dir, exist_ok=True)
    safe_board = re.sub(r"[^A-Za-z0-9._-]+", "_", board or "unknown_board")
    safe_ver = re.sub(r"[^A-Za-z0-9._-]+", "_", stock_version or "unknown_ver")
    bin_name = f"ChituUpgrade_{safe_board}_{safe_ver}.bin"
    bin_path = os.path.join(out_dir, bin_name)
    report_path = os.path.join(out_dir, f"board_report_{safe_board}_{safe_ver}.txt")

    def _dl_cb(frac: float, msg: str):
        if progress_cb:
            progress_cb(0.80 * frac, msg)

    dl = fetch_stock_firmware(ip, bin_path, progress_cb=_dl_cb, cancel_check=cancel_check)

    def _rep_cb(frac: float, msg: str):
        if progress_cb:
            progress_cb(0.80 + 0.18 * frac, msg)

    save_board_report(ip, report_path, progress_cb=_rep_cb)

    # Append dumped stock firmware checksums to board_report.txt and CHECKSUMS.txt
    extra = (
        "\n=== Dumped Stock Firmware Checksums ===\n"
        f"File:   {bin_name}\n"
        f"Size:   {dl['size']} bytes\n"
        f"MD5:    {dl['md5']}\n"
        f"SHA256: {dl['sha256']}\n"
    )
    with open(report_path, "a", encoding="utf-8") as f:
        f.write(extra)

    checks_path = os.path.join(out_dir, "CHECKSUMS.txt")
    with open(checks_path, "w", encoding="utf-8") as f:
        f.write(f"MD5:    {dl['md5']}  {bin_name}\n")
        f.write(f"SHA256: {dl['sha256']}  {bin_name}\n")
        f.write(f"Size:   {dl['size']} bytes\n")

    if progress_cb:
        progress_cb(1.0, f"Firmware dump complete ({dl['size'] / (1024*1024):.1f} MB)")
    return {
        "out_dir": out_dir,
        "bin_path": bin_path,
        "bin_name": bin_name,
        "report_path": report_path,
        "size": dl["size"],
        "md5": dl["md5"],
        "sha256": dl["sha256"],
    }

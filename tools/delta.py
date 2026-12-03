#!/usr/bin/env python3
"""Self-verifying pure-Python binary delta patcher (SGPATCH1).

Creates compact, LZMA-compressed binary deltas between a stock UBIFS volume
(`raw/customer.bin`) and the modified CFW volume (`customer.ubifs`), using only
the Python standard library (zero third-party or OS-specific dependencies).

The patch contains only COPY instructions referencing the user's own stock image
plus the new CFW bytes, and embeds SHA-256 checksums of both the required stock
input and the expected output so any mismatch or corruption is rejected.

CLI usage:
  python3 tools/delta.py create <old.bin> <new.bin> <out.sgpatch>
  python3 tools/delta.py apply  <old.bin> <patch.sgpatch> <out.bin>
  python3 tools/delta.py info   <patch.sgpatch>
"""

import argparse
import hashlib
import lzma
import os
import struct
import sys
import time

MAGIC = b"SGPATCH1"
HEADER_FMT = "<8sQQ32s32s"
HEADER_SIZE = struct.calcsize(HEADER_FMT)

OP_COPY = 0x00
OP_LIT = 0x01
OP_EOF = 0xFF

# Anchor size and indexing stride tuned for UBIFS volumes (~30-36 MB)
ANCHOR_LEN = 64
INDEX_STEP = 32
EXTEND_CHUNK = 4096


def _put_varint(out: bytearray, n: int) -> None:
    while n >= 0x80:
        out.append((n & 0x7F) | 0x80)
        n >>= 7
    out.append(n)


def _get_varint(buf: bytes, pos: int) -> tuple[int, int]:
    val = 0
    shift = 0
    blen = len(buf)
    while True:
        if pos >= blen:
            raise ValueError("Truncated varint in patch stream")
        b = buf[pos]
        pos += 1
        val |= (b & 0x7F) << shift
        if not (b & 0x80):
            return val, pos
        shift += 7
        if shift > 63:
            raise ValueError("Varint overflow in patch stream")


def parse_header(patch_bytes: bytes) -> dict:
    if len(patch_bytes) < HEADER_SIZE:
        raise ValueError("Patch file too small")
    magic, old_size, new_size, old_sha, new_sha = struct.unpack_from(HEADER_FMT, patch_bytes, 0)
    if magic != MAGIC:
        raise ValueError("Not an SGPATCH1 file (bad magic)")
    return {
        "old_size": old_size,
        "new_size": new_size,
        "old_sha256": old_sha.hex(),
        "new_sha256": new_sha.hex(),
        "payload_size": len(patch_bytes) - HEADER_SIZE,
    }


def create_bytes(old_bytes: bytes, new_bytes: bytes, preset: int = 6) -> bytes:
    """Create a self-verifying SGPATCH1 delta from old_bytes to new_bytes."""
    old_len = len(old_bytes)
    new_len = len(new_bytes)
    old_sha = hashlib.sha256(old_bytes).digest()
    new_sha = hashlib.sha256(new_bytes).digest()

    # Build anchor index on old_bytes (keep first occurrence of each anchor)
    index: dict[bytes, int] = {}
    limit = old_len - ANCHOR_LEN + 1
    for off in range(0, max(0, limit), INDEX_STEP):
        key = old_bytes[off:off + ANCHOR_LEN]
        if key not in index:
            index[key] = off

    ops = bytearray()
    lit = bytearray()

    def flush_lit() -> None:
        if lit:
            ops.append(OP_LIT)
            _put_varint(ops, len(lit))
            ops.extend(lit)
            lit.clear()

    i = 0
    while i + ANCHOR_LEN <= new_len:
        key = new_bytes[i:i + ANCHOR_LEN]
        old_off = index.get(key)
        if old_off is None:
            lit.append(new_bytes[i])
            i += 1
            continue

        # Backtrack into pending literal buffer in case the match started earlier
        back = 0
        max_back = min(len(lit), old_off)
        while back < max_back and old_bytes[old_off - back - 1] == lit[len(lit) - back - 1]:
            back += 1
        if back:
            del lit[len(lit) - back:]
            old_off -= back
            i -= back

        # Extend match forward in fast 4 KB chunks, then byte-by-byte
        mlen = ANCHOR_LEN + back
        max_len = min(old_len - old_off, new_len - i)
        while mlen + EXTEND_CHUNK <= max_len and (
            old_bytes[old_off + mlen:old_off + mlen + EXTEND_CHUNK]
            == new_bytes[i + mlen:i + mlen + EXTEND_CHUNK]
        ):
            mlen += EXTEND_CHUNK
        while mlen < max_len and old_bytes[old_off + mlen] == new_bytes[i + mlen]:
            mlen += 1

        flush_lit()
        ops.append(OP_COPY)
        _put_varint(ops, old_off)
        _put_varint(ops, mlen)
        i += mlen

    if i < new_len:
        lit.extend(new_bytes[i:])
    flush_lit()
    ops.append(OP_EOF)

    compressed = lzma.compress(bytes(ops), format=lzma.FORMAT_XZ, preset=preset)
    header = struct.pack(HEADER_FMT, MAGIC, old_len, new_len, old_sha, new_sha)
    return header + compressed


def apply_bytes(old_bytes: bytes, patch_bytes: bytes, progress_cb=None) -> bytes:
    """Apply an SGPATCH1 delta to old_bytes, verifying input and output SHA-256."""
    hdr = parse_header(patch_bytes)
    if len(old_bytes) != hdr["old_size"]:
        raise ValueError(
            f"Stock image size mismatch: expected {hdr['old_size']} bytes, got {len(old_bytes)}"
        )
    actual_old_sha = hashlib.sha256(old_bytes).hexdigest()
    if actual_old_sha != hdr["old_sha256"]:
        raise ValueError(
            f"Stock image SHA-256 mismatch: expected {hdr['old_sha256'][:16]}..., got {actual_old_sha[:16]}..."
        )

    if progress_cb:
        progress_cb(0.15, "Decompressing binary patch...")
    ops = lzma.decompress(patch_bytes[HEADER_SIZE:])

    new_size = hdr["new_size"]
    out = bytearray(new_size)
    pos = 0
    out_pos = 0
    ops_len = len(ops)
    old_len = len(old_bytes)
    next_pct = 0.25

    while pos < ops_len:
        op = ops[pos]
        pos += 1
        if op == OP_COPY:
            off, pos = _get_varint(ops, pos)
            length, pos = _get_varint(ops, pos)
            if off + length > old_len or out_pos + length > new_size:
                raise ValueError("Patch COPY operation out of bounds")
            out[out_pos:out_pos + length] = old_bytes[off:off + length]
            out_pos += length
        elif op == OP_LIT:
            length, pos = _get_varint(ops, pos)
            if pos + length > ops_len or out_pos + length > new_size:
                raise ValueError("Patch LITERAL operation out of bounds")
            out[out_pos:out_pos + length] = ops[pos:pos + length]
            pos += length
            out_pos += length
        elif op == OP_EOF:
            break
        else:
            raise ValueError(f"Unknown patch opcode: 0x{op:02x}")

        if progress_cb and new_size > 0:
            frac = 0.20 + 0.65 * (out_pos / new_size)
            if frac >= next_pct:
                progress_cb(frac, "Applying CFW delta patch...")
                next_pct = frac + 0.08

    if out_pos != new_size:
        raise ValueError(f"Patch output size mismatch: expected {new_size}, wrote {out_pos}")

    if progress_cb:
        progress_cb(0.90, "Verifying generated UBIFS SHA-256...")
    result = bytes(out)
    actual_new_sha = hashlib.sha256(result).hexdigest()
    if actual_new_sha != hdr["new_sha256"]:
        raise ValueError(
            f"Generated UBIFS SHA-256 mismatch: expected {hdr['new_sha256'][:16]}..., got {actual_new_sha[:16]}..."
        )
    if progress_cb:
        progress_cb(1.0, "UBIFS verified OK")
    return result


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    c = sub.add_parser("create", help="Create a binary delta patch")
    c.add_argument("old_file")
    c.add_argument("new_file")
    c.add_argument("patch_file")
    c.add_argument("--preset", type=int, default=6, help="LZMA compression preset (0-9, default 6)")

    a = sub.add_parser("apply", help="Apply a binary delta patch and verify SHA-256")
    a.add_argument("old_file")
    a.add_argument("patch_file")
    a.add_argument("out_file")

    inf = sub.add_parser("info", help="Print patch header metadata")
    inf.add_argument("patch_file")

    args = ap.parse_args()
    if args.cmd == "create":
        t0 = time.monotonic()
        old_b = open(args.old_file, "rb").read()
        new_b = open(args.new_file, "rb").read()
        patch = create_bytes(old_b, new_b, preset=args.preset)
        # Immediate round-trip verification
        check = apply_bytes(old_b, patch)
        assert check == new_b, "Round-trip verification failed!"
        os.makedirs(os.path.dirname(os.path.abspath(args.patch_file)), exist_ok=True)
        with open(args.patch_file, "wb") as f:
            f.write(patch)
        dt = time.monotonic() - t0
        print(f"Created {args.patch_file}: {len(patch):,} bytes ({len(patch)/1024:.1f} KB) in {dt:.2f} s — round-trip SHA-256 OK")
    elif args.cmd == "apply":
        t0 = time.monotonic()
        old_b = open(args.old_file, "rb").read()
        patch = open(args.patch_file, "rb").read()
        out_b = apply_bytes(old_b, patch)
        os.makedirs(os.path.dirname(os.path.abspath(args.out_file)), exist_ok=True)
        with open(args.out_file, "wb") as f:
            f.write(out_b)
        dt = time.monotonic() - t0
        print(f"Applied {args.patch_file} -> {args.out_file}: {len(out_b):,} bytes in {dt:.2f} s — SHA-256 verified OK")
    elif args.cmd == "info":
        hdr = parse_header(open(args.patch_file, "rb").read())
        for k, v in hdr.items():
            print(f"{k}: {v}")


if __name__ == "__main__":
    main()

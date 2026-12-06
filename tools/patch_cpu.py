#!/usr/bin/env python3
"""Pace three verified busy loops in stock chitu (customer volume only) and fix the resin-low resume.

Supports Saturn 4 Ultra 16K Rev A (V1.5.9), 16K Rev B (V1.5.7B), 12K Rev A (V1.5.3), and 12K Rev B (V1.5.4B),
auto-selected strictly by stock chitu SHA-256. Refuses any unknown or already-patched binary.

Usage: python3 tools/patch_cpu.py [--ui-ms N] STOCK_CHITU OUTPUT_CHITU
--ui-ms: the UI loop's sleep, 1-65 ms (default 50). libsgtap (sgsys.c) replaces it at run time with the
dashboard's value: its usleep() wrapper recognises the call from the UI stub by its return address
UI_STUB + 8, so keep this stub layout in sync with sgaddr.h (SG_U_STUB).

Resume after the low-resin pause: the probe stage stops the job with wait code 11 ("the resin pos is
abnormal low"). The suspend handler does not know code 11, logs "unknown wait %x" and resumes into
PRINT instead of LEVEL, skipping levelling. RESUME_STUB redirects wait code 11 to LEVEL (P+0x5c) and
leaves every other unknown code on the stock PRINT target (P+0x8c).
"""
import hashlib
import os
import struct
import sys
from pathlib import Path

BASE = 0x10000  # executable PT_LOAD maps file offset zero here

PROFILES = {
    # Saturn 4 Ultra 16K Rev A (V1.5.9, zhinengpai-3dbs009)
    "e91bd45a4688c3435235214064d36be2c24e02dd6fd56c2532f0ed772333f318": {
        "name": "s4u16k_revA V1.5.9",
        "gap_file": 0x2b14b4,
        "usleep_plt": 0x18598,
        "ui_loop": 0x188ac,
        "ui_back": 0x188b4,
        "cam_loop": 0xd5468,
        "cam_back": 0xd5480,
        "udp_poll": 0xea428,
        "resume_at": 0x7889c,
        "resume_old": 0xE1A01004,       # mov r1, r4 (r4 = P+0x8c here)
        "resume_ldr": 0xE59422E8,       # ldr r2, [r4, #0x2e8] -> P+0x374 wait code
        "resume_eq":  0x01A01007,       # moveq r1, r7 (LEVEL state P+0x5c)
        "resume_ne":  0x11A01004,       # movne r1, r4 (stock PRINT target)
    },
    # Saturn 4 Ultra 16K Rev B (V1.5.7B, zhinengpai-3dbs009s)
    "759ff9fcc18863d1f7569eacdd034859d0f291390176c89bbc48e17dcf8ea16b": {
        "name": "s4u16k_revB V1.5.7B",
        "gap_file": 0x2b164c,
        "usleep_plt": 0x18598,
        "ui_loop": 0x188b0,
        "ui_back": 0x188b8,
        "cam_loop": 0xd5598,
        "cam_back": 0xd55b0,
        "udp_poll": 0xea558,
        "resume_at": 0x789cc,
        "resume_old": 0xE1A01004,       # mov r1, r4 (r4 = P+0x8c here)
        "resume_ldr": 0xE59422E8,       # ldr r2, [r4, #0x2e8] -> P+0x374 wait code
        "resume_eq":  0x01A01007,       # moveq r1, r7 (LEVEL state P+0x5c)
        "resume_ne":  0x11A01004,       # movne r1, r4 (stock PRINT target)
    },
    # Saturn 4 Ultra 12K Rev A (V1.5.3, zhinengpai-3ds006)
    "3739edbc588d0cabe34ba29b901ce2fc56b34dec10e51c211d961639363a9c02": {
        "name": "s4u12k_revA V1.5.3",
        "gap_file": 0x2a6638,
        "usleep_plt": 0x18598,
        "ui_loop": 0x18894,
        "ui_back": 0x1889c,
        "cam_loop": 0xcbd48,
        "cam_back": 0xcbd60,
        "udp_poll": 0xe09b8,
        "resume_at": 0x72e3c,
        "resume_old": 0xE284108C,       # add r1, r4, #0x8c (r4 = P here)
        "resume_ldr": 0xE5942344,       # ldr r2, [r4, #0x344] -> P+0x344 wait code
        "resume_eq":  0x01A01009,       # moveq r1, r9 (LEVEL state P+0x5c)
        "resume_ne":  0x1284108C,       # addne r1, r4, #0x8c (stock PRINT target)
    },
    # Saturn 4 Ultra 12K Rev B (V1.5.4B, zhinengpai-3ds006s)
    "c4e74ff8cb0ceb3ccdacdde03a910f0b6c349e6c67903ef93185919a237c1629": {
        "name": "s4u12k_revB V1.5.4B",
        "gap_file": 0x2a6788,
        "usleep_plt": 0x18598,
        "ui_loop": 0x18898,
        "ui_back": 0x188a0,
        "cam_loop": 0xcbe30,
        "cam_back": 0xcbe48,
        "udp_poll": 0xe0aa0,
        "resume_at": 0x72f24,
        "resume_old": 0xE284108C,       # add r1, r4, #0x8c (r4 = P here)
        "resume_ldr": 0xE5942344,       # ldr r2, [r4, #0x344] -> P+0x344 wait code
        "resume_eq":  0x01A01009,       # moveq r1, r9 (LEVEL state P+0x5c)
        "resume_ne":  0x1284108C,       # addne r1, r4, #0x8c (stock PRINT target)
    },
}


def branch(at, target, cond=0xE, link=False):
    delta = target - (at + 8)
    if delta % 4 or not -(1 << 25) <= delta < (1 << 25):
        raise ValueError("branch target out of range")
    return (cond << 28) | (0x0B000000 if link else 0x0A000000) | ((delta // 4) & 0xFFFFFF)


def movw_r0(value):
    if not 0 <= value <= 0xFFFF:
        raise ValueError("movw immediate out of range")
    return 0xE3000000 | ((value >> 12) << 16) | (value & 0xFFF)


def main():
    args = sys.argv[1:]
    ui_ms = 50
    if len(args) == 4 and args[0] == "--ui-ms":
        ui_ms = int(args[1])
        args = args[2:]
    if len(args) != 2 or not 1 <= ui_ms <= 65:
        sys.exit(__doc__)
    src, dst = map(Path, args)
    data = bytearray(src.read_bytes())
    digest = hashlib.sha256(data).hexdigest()
    prof = PROFILES.get(digest)
    if not prof:
        sys.exit(f"unexpected chitu SHA256 {digest}; refusing CPU patch")

    gap_file = prof["gap_file"]
    ui_stub = BASE + gap_file
    camera_stub = ui_stub + 12
    resume_stub = ui_stub + 24
    new_load_size = gap_file + 44

    if data[gap_file:gap_file + 44] != b"\0" * 44:
        sys.exit("executable file gap is not empty")
    # ELF32 program header 3 is the first R-X PT_LOAD. Extend it by 44 bytes
    # into its existing zero-filled file gap (UI, camera and resume stubs), well before the next LOAD.
    ph = 52 + 3 * 32
    if struct.unpack_from("<8I", data, ph) != (
        1, 0, 0x10000, 0x10000, gap_file, gap_file, 5, 0x10000
    ):
        sys.exit("unexpected ELF executable program header")

    def put(addr, expected, words):
        off = addr - BASE
        old = data[off:off + len(expected) * 4]
        if old != struct.pack("<" + "I" * len(expected), *expected):
            sys.exit(f"unexpected instruction at {addr:#x}: {old.hex()}")
        data[off:off + len(words) * 4] = struct.pack("<" + "I" * len(words), *words)

    # Main: UI update; lv_timer_handler; branch back -> route through ui_ms usleep.
    put(prof["ui_back"], [0xEAFFFFFC], [branch(prof["ui_back"], ui_stub)])
    put(ui_stub, [0, 0, 0], [
        movw_r0(ui_ms * 1000),
        branch(ui_stub + 4, prof["usleep_plt"], link=True),
        branch(ui_stub + 8, prof["ui_loop"]),
    ])
    # Camera scan: camera_flags bit 0 busy spin -> add 20 ms sleep on that branch.
    put(prof["cam_back"], [0x1AFFFFF8], [branch(prof["cam_back"], camera_stub, cond=1)])
    put(camera_stub, [0, 0, 0], [
        movw_r0(20000),
        branch(camera_stub + 4, prof["usleep_plt"], link=True),
        branch(camera_stub + 8, prof["cam_loop"]),
    ])
    # UDP 12300: poll(two fds, 0 ms) -> poll(two fds, 20 ms).
    put(prof["udp_poll"], [0xE3A02000], [0xE3A02014])
    # Resume after the low-resin pause: wait code 11 -> LEVEL state.
    put(prof["resume_at"], [prof["resume_old"]], [branch(prof["resume_at"], resume_stub)])
    put(resume_stub, [0, 0, 0, 0, 0], [
        prof["resume_ldr"],
        0xE352000B,                      # cmp r2, #0xb
        prof["resume_eq"],
        prof["resume_ne"],
        branch(resume_stub + 16, prof["resume_at"] + 4),
    ])
    struct.pack_into("<II", data, ph + 16, new_load_size, new_load_size)

    mode = src.stat().st_mode & 0o777
    dst.write_bytes(data)
    os.chmod(dst, mode)
    print(f"CPU patch ({prof['name']}): {src} -> {dst}, SHA256 {hashlib.sha256(data).hexdigest()}")
    print(f"UI {ui_ms} ms; camera scan 20 ms; UDP 12300 poll 20 ms; resume after low resin -> level")


if __name__ == "__main__":
    main()

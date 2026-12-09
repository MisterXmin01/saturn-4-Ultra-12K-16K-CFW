#!/usr/bin/env python3
"""gauge_fw.py - 40 Hz patch for the 16K strain-gauge board firmware (+ probe and revert images).

The 16K reads its load cell through a small STM32 board on /dev/ttyS1. chitu flashes that board at EVERY boot from
/customer/resources/upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin (YMODEM, the board's bootloader decides from the header
whether to take it). Stock firmware: CS1237 at 10 Hz, the conversion restarted before every sample, the UART answer
blocked until the sample is done -> one reading every ~197 ms, ~170 ms old (docs/strain_gauge_board_fw.txt).

The patch (code bytes of the stock 1.1.0 file, nothing else):
  * sampler 0x08004ae0: write the CS1237 configuration 0x1C (40 Hz, PGA 128, channel A) once, then let the ADC run;
    read a sample only when DOUT/DRDY is already low (never waits) and keep it as "latest" for the UART answer;
    rewrite the configuration when no sample came for 80 ms (boot, ADC reset to its 10 Hz default, stall).
  * Read() 0x080048b6 / WriteConfig() 0x08004998: the 'PA6 = output' call at their start becomes two NOPs, so the MCU
    no longer drives DOUT high while the ADC drives it low (DRDY); both still switch PA6 to input with pull-up.
Header: version byte (offset 6) set as asked, MD5 field (0x10-0x1f) = MD5 of the image; size and date unchanged.

Images (all under the SAME file name on the printer):
  1_probe  : stock code, header version N     -> tests that the bootloader takes a changed header; behaviour unchanged
  2_40hz   : 40 Hz code, header version N+1
  3_revert : stock code, header version N+2   -> back to stock behaviour (a newer header, so a bootloader that only
             takes newer versions takes it too; it stands to 2_40hz exactly as 2_40hz stood to the image before it)
  4_640hz  : 640 Hz + IIR filter (K = 3) code, header version N+3 -> a new value every ~1.6 ms for 80 / 120 polls per second
  5_revert2: stock code, header version N+4   -> the way back from 4_640hz (as 3_revert from 2_40hz)
640 Hz code (docs/strain_gauge_board_fw.txt "640 Hz + IIR FILTER"): the sampler as in 40 Hz but WriteConfig(0x2C) and a 20 ms
resync, and the old ReadSample 0x08004ab8 (its only caller was the stock sampler) becomes the filter POST:
latest += (sample - latest) >> 3, then the sample time. Noise ~0.7 g rms (like native 40 Hz), -3 dB ~14 Hz, delay ~11 ms.

Usage:
  tools/gauge_fw.py info FILE [FILE..]       header, MD5 check, which code (stock / 40 Hz patch / unknown)
  tools/gauge_fw.py build STOCK OUTDIR [--ver N]   (N default 6; the stock header says 1.1.5)
  tools/gauge_fw.py disasm FILE              the patched region (needs capstone)
Get the stock file from an unpacked image (work/<target>/fs/customer/resources/) or from the printer:
  curl -o gauge_stock.bin http://<ip>:3030/customer/resources/upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin
Standard library only (capstone only for 'disasm'). Output goes to a git-ignored folder: never commit these files.
"""
import argparse
import hashlib
import os
import struct
import sys

NAME = "upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin"
STOCK_MD5 = "b6979fd45a811fac2e7a1e74742c9ef9"        # whole stock file (16K Rev A V1.5.9 and Rev B V1.5.7B)
STOCK_CODE_MD5 = "be888c2f1f335d1b7a71a598c6180e4e"   # its image part (= header MD5 field)
FILE_SIZE = 16296
HDR = 0x800
BASE = 0x08004000                                     # image link address

# (address, stock bytes, new bytes)
PATCHES = [
    # Read(): 'bl 0x08004856' (PA6 output) -> 2 x 'mov r8, r8'
    (0x080048b6, "fff7ceff", "c046c046"),
    # WriteConfig(): 'bl 0x08004856' (PA6 output) -> 2 x 'mov r8, r8'
    (0x08004998, "fff75dff", "c046c046"),
    # sampler 0x08004ae0..0x08004b1b (code + its literal pool, 60 bytes)
    (0x08004ae0,
     "10b500f0adff0a4c236898420ed2db431818632809d900f0a3ff2060054c2000fff7daff2268044b1a6010bdc01af0e7"
     "dc000020bc000020d0000020",
     # push {r4,lr}; ldr r4,=0x200000d0; bl HAL_GetTick; ldr r3,[r4,#0xc]; subs r0,r0,r3; cmp r0,#80; bls check
     # movs r0,#0x1c; bl WriteConfig; b read
     # check: movs r0,#0xa0; lsls r0,#23; movs r1,#0x40; bl HAL_GPIO_ReadPin(GPIOA,PA6); cmp r0,#0; bne done
     # read: bl Read; str r0,[r4]; bl HAL_GetTick; str r0,[r4,#0xc]; bl PA6_input
     # done: pop {r4,pc}; .word 0x200000d0
     "10b50d4c00f0acffe368c01a502803d91c20fff74fff06e0a020c005402100f087fe002807d1fff7d5fe206000f098ff"
     "e060fff78ffe10bdd0000020"),
]


# 640 Hz + filter: the same two NOP sites as 40 Hz, plus (address, stock bytes, new bytes)
PATCHES_640 = [
    PATCHES[0], PATCHES[1],
    # POST (was ReadSample): push {lr}; ldr r3,[r4]; subs r0,r0,r3; asrs r0,r0,#3; adds r0,r0,r3; str r0,[r4];
    # bl HAL_GetTick; str r0,[r4,#0xc]; pop {pc}
    (0x08004ab8, "10b504000c20fff769fffff7f7fe206010bd0000", "00b52368c01ac010c018206000f0bcffe06000bd"),
    # sampler: push {r4,lr}; ldr r4,=0x200000d0; bl HAL_GetTick; ldr r3,[r4,#0xc]; subs r0,r0,r3; cmp r0,#20; bls check
    # movs r0,#0x2c; bl WriteConfig; b read; check: PA6 low? (bne done); read: bl Read; bl POST; bl PA6_input;
    # done: pop {r4,pc}; 2 x nop; .word 0x200000d0
    (0x08004ae0, PATCHES[2][1],
     "10b50d4c00f0acffe368c01a142803d92c20fff74fff06e0a020c005402100f087fe002805d1fff7d5fefff7d5fffff791fe10bdc046c046"
     "d0000020"),
]
KINDS = {"40hz": PATCHES, "640hz": PATCHES_640}


def md5(b):
    return hashlib.md5(b).hexdigest()


def at(data, addr, n):
    o = HDR + addr - BASE
    return data[o:o + n]


def put(data, addr, b):
    o = HDR + addr - BASE
    data[o:o + len(b)] = b


def code_kind(data):
    """'stock', '40hz', '640hz' or 'unknown' from the bytes at the patch sites."""
    for kind, pl in KINDS.items():
        if all(at(data, a, len(bytes.fromhex(new))).hex() == new for a, old, new in pl):
            return kind
    if all(at(data, a, len(bytes.fromhex(old))).hex() == old for a, old, new in PATCHES_640):
        return "stock"
    return "unknown"


def header(data):
    date = "%d%02d-%02d-%02d" % tuple(data[0:4])
    ver = "%d.%d.%d" % tuple(data[4:7])
    size = struct.unpack_from("<I", data, 12)[0]
    field = data[16:32].hex()
    return date, ver, size, field


def info(path):
    data = open(path, "rb").read()
    print(path)
    print("  size %d, md5 %s%s" % (len(data), md5(data), "  (= stock 1.1.0)" if md5(data) == STOCK_MD5 else ""))
    if len(data) != FILE_SIZE:
        print("  NOT a 16K gauge board image (size)")
        return 1
    date, ver, size, field = header(data)
    img = data[HDR:]
    ok = field == md5(img) and size == len(img)
    print("  header: date %s, version %s, size %d, MD5 field %s -> %s" %
          (date, ver, size, field, "consistent" if ok else "INCONSISTENT (the board would refuse or misflash it)"))
    print("  code: %s%s" % (code_kind(data), "  (image MD5 = stock code)" if md5(img) == STOCK_CODE_MD5 else ""))
    return 0 if ok else 1


def make(stock, code, ver):
    d = bytearray(stock)
    for addr, old, new in KINDS.get(code, []):
        put(d, addr, bytes.fromhex(new))
    d[6] = ver
    d[16:32] = hashlib.md5(bytes(d[HDR:])).digest()
    return bytes(d)


def build(stock_path, out, ver):
    stock = open(stock_path, "rb").read()
    if md5(stock) != STOCK_MD5 or len(stock) != FILE_SIZE:
        sys.exit("refused: %s is not the stock %s (md5 %s, want %s)" % (stock_path, NAME, md5(stock), STOCK_MD5))
    if stock[16:32].hex() != STOCK_CODE_MD5 or md5(stock[HDR:]) != STOCK_CODE_MD5:
        sys.exit("refused: stock header MD5 field does not match its image")
    for addr, old, new in PATCHES + PATCHES_640:
        if at(stock, addr, len(bytes.fromhex(old))).hex() != old or len(old) != len(new):
            sys.exit("refused: unexpected bytes at %#x" % addr)
    if not 6 <= ver <= 246:
        sys.exit("refused: --ver must be 6..250 (stock header is 1.1.5; use a number above any image flashed before)")
    plan = [("1_probe", "stock", ver), ("2_40hz", "40hz", ver + 1), ("3_revert", "stock", ver + 2),
            ("4_640hz", "640hz", ver + 3), ("5_revert2", "stock", ver + 4)]
    lines = []
    for sub, code, v in plan:
        b = make(stock, code, v)
        assert code_kind(b) == code and b[16:32] == hashlib.md5(b[HDR:]).digest()
        d = os.path.join(out, sub)
        os.makedirs(d, exist_ok=True)
        p = os.path.join(d, NAME)
        with open(p, "wb") as f:
            f.write(b)
        lines.append("%s  %s/%s" % (md5(b), sub, NAME))
        print("%-9s code %-5s header 1.1.%-3d md5 %s" % (sub, code, v, md5(b)))
    lines.append("%s  stock/%s" % (STOCK_MD5, NAME))
    with open(os.path.join(out, "MD5SUMS"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("-> %s (MD5SUMS written). Install under the same name: /customer/resources/%s" % (out, NAME))


def disasm(path):
    import capstone
    data = open(path, "rb").read()
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB | capstone.CS_MODE_MCLASS)
    kind = code_kind(data)
    for addr, old, new in KINDS.get(kind, PATCHES_640):
        n = len(bytes.fromhex(old)) - (12 if addr == 0x08004ae0 else 0)
        n = n if kind == "stock" else len(bytes.fromhex(new)) - (4 if addr == 0x08004ae0 else 0)
        for i in md.disasm(at(data, addr, n), addr):
            print("%08x: %-10s %-6s %s" % (i.address, i.bytes.hex(), i.mnemonic, i.op_str))
        print()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    a = sp.add_parser("info")
    a.add_argument("files", nargs="+")
    a = sp.add_parser("build")
    a.add_argument("stock")
    a.add_argument("outdir")
    a.add_argument("--ver", type=int, default=6)
    a = sp.add_parser("disasm")
    a.add_argument("file")
    o = ap.parse_args()
    if o.cmd == "info":
        sys.exit(max(info(p) for p in o.files))
    if o.cmd == "build":
        build(o.stock, o.outdir, o.ver)
    if o.cmd == "disasm":
        disasm(o.file)


if __name__ == "__main__":
    main()

UPSTREAM Tritorio/saturn4-fw - what it holds that this repo does not (survey 2026-12-09)
=====================================================================================
Source: https://github.com/Tritorio/saturn4-fw (main a6d06e85, 2026-11-08), GPL-3.0 like this repo.

CODE AND DOCS
  This repo descends from it and is ahead on every file: no file exists only upstream, and the docs that differ
  (ARCHITECTURE, BUILDING, board_compat, stock_checksums, strain_gauge_board_fw) are supersets here. Nothing to merge.
  Upstream releases: v1.0 (mod 8.43), v1.1 (8.45), v1.1.1, v1.1.2, v1.1.3 (8.47), v1.1.4 (8.48, build 54). No assets.

OPEN PR #2 (csreades, branch build-plate-jog-stock-mode, head 0de0e198, last update 2026-12-05) - NOT in this repo
  Build plate Home / jog with load-cell protection, on-demand resin level probe, mixing heights, camera light, Stock Mode,
  plus a busy-query fix for lost "axis 0 is idle" log lines. 16K Rev A V1.5.9 addresses only.
  Copied here for reference (not compiled, not ported):
    pr2_build_plate_jog.txt  its RE note: remote command table (file off 0x2c4934, 16-byte rows), axis_home 0x53774,
                             axis_stop 0x535b8, axis struct fields +0x48..+0x4b, light handler 0xb2310, PWM 0x883a8 / table 0x2e16b0,
                             resin probe handler 0x78ff8 (volume formula 0x79154), stepper_busy 0x89e90 (FE 10 <idx> query),
                             step-down probe data (resin wets the plate: force goes NEGATIVE ~-20 g/mm at first contact).
    pr2_sgjog.c.txt          the module (720 lines) with its signature tables jg_sig / lt_sig.
  To port: find the same functions on the other 3 targets (tools/analysis/check_addrs.py style), add to sgaddr.h.

ISSUE #1 (Patrykvel, 2026-11-07) "Board report from Saturn 4 ultra 12k - newest firmware" (report header says 16K: script text)
  SoC INFINITY2M SSC011A-S01A-S, kernel 4.9.84, Buildroot 2021.11 (-gf7113b2a8-dirty). Flash layout = ours (see issue #3).
  eMMC manfid 0x000089 oemid 0x0151 date 10/2025 size_sectors 15286272.
  chitu md5 12e97f3b0a76caca32d73fb6adee11ae, size 2863692, versions "V1.5.3 V3.0.0"; ChituFPGA.bin md5 2a3ccdff7e9487f7ea46cf0f0d8baf1b;
  stored ChituUpgrade.bin md5 ebb687338eac8230fda5edb4164245b9 (compare with docs/stock_checksums.txt 12K Rev A 4d4c6812...: differs).
  USB: a108:2240 "UC01 HD Camera", 1a86:8091 hub, a69c:8d81 AIC 8800D80 Wi-Fi.
  Log: "image_fpga_compress ticks: 334..417" per layer (12K), "fpga_stepper_ctrl: speed = 0, _speed = 2".
  Links (Google Drive, said to come from Elegoo's Discord, NOT downloaded, NOT verified):
    "1.5.3 for PCB without Caps"  https://drive.google.com/file/d/10Wj-ybaExAiUXmqrlOFr-gy-3Wx3n3BT/view
    "1.5.3B for PCB with Caps"    https://drive.google.com/file/d/1QmsRFDWe7oBDr7sIIS36FnZOm-u_Xpd4/view
  ("with Caps" is probably the Rev B board line, cf. the "B" firmware suffix: unconfirmed.) Treat as untrusted: check the md5 against tools/targets.py first.

ISSUE #3 (WhiteWarrior625, 2026-11-28) "Board report: newer 16K board on stock V1.5.6B (FPGA 4.3, LCD b3.1e)"
  16K on stock V1.5.6B: chitu md5 e2510b7c0849830e349439cae83d2080, size 2908180, versions "V1.5.6 V3.0.0";
  gauge image b6979fd4... = stock; FPGA 4.3 / LCD b3.1e (Rev A baseline: 3.3 / b3.13); "dev_16k fpga get online:1";
  image_fpga_compress ticks 923..973 (16K); stepper log speed = 893, _speed = 15.
  eMMC name MMC8GB manfid 0x000032 oemid 0x0101 date 12/2025 size_sectors 15307776 (a second eMMC vendor).
  USB: 1609:3a04 USB disk, a108:2240 "Ingenic HD Web Camera" (same id, other name), 1a86:8091 hub, a69c:8d81 AIC 8800D80.
  Flash layout (both reports, identical to docs/board_compat.txt):
    mtd0..3 IPL0/IPL1/IPL_CUST0/IPL_CUST1 393216 each, mtd4/5 UBOOT0/1 786432, mtd6/7 ENV/ENV1 262144, mtd8 KEY_CUST 131072,
    mtd9 LOGO 393216, mtd10 KERNEL 5242880, mtd11 RECOVERY 5242880, mtd12 UBI 118226944;
    ubi0_0 rootfs 46219264, ubi0_1 miservice 12697600, ubi0_2 customer 39870464, ubi0_3 appconfigs 4317184, ubi0_4 parameter 4317184.
  V1.5.6B is not one of our 4 targets (16K Rev B is V1.5.7B): such a printer must be updated to the supported stock first.
  Comment (Patrykvel, 2026-12-03): his fork adds more variants; asks for the cached V1.5.9B image (tools/fetch_stock.py does this).

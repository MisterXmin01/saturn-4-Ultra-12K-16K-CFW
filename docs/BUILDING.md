# Building and flashing

## 1. Tools
Linux or WSL2. `tools/setup_env.sh --check` reports what is missing, `tools/setup_env.sh --all` installs it:
`python3`, `xxd`, `xz-utils`, `squashfs-tools`, `mtd-utils` (`mkfs.ubifs`, `ubinize`), `u-boot-tools`,
`fakeroot`, `binwalk`, `binutils`, the ARM cross compiler `gcc-arm-linux-gnueabihf`, and a Python venv
(`.venv`) with `ubi_reader` and `capstone`. `Pillow` (system Python) is only needed for the manual tools.
For the manual screenshots and dashboard tests you also need headless Chrome.

## 2. The stock firmware (not in this repository)
Download the official Elegoo stock firmware matching your exact printer and board revision (all checksums:
`docs/stock_checksums.txt`, full registry: `tools/targets.py`):

| Target | Stock FW | `cbd_board_name` | Stock `.bin` MD5 | Unpacked `work/` dir |
|---|---|---|---|---|
| 16K Rev A | `V1.5.9` | `zhinengpai-3dbs009` | `2fa5c763a49e565b963ec0cf87704762` | `work/s4u16k_v159` |
| 16K Rev B | `V1.5.7B` | `zhinengpai-3dbs009s` | `769c9b1068e9c6d71318a1c49b72208d` | `work/s4u16k_v157B` |
| 12K Rev A | `V1.5.3` | `zhinengpai-3ds006` | `4d4c681251e0639aa9abee708ccb9b5c` | `work/s4u12k_v153` |
| 12K Rev B | `V1.5.4B` | `zhinengpai-3ds006s` | `aefc7970734a940e05863824bade1987` | `work/s4u12k_v154B` |

**Never cross-flash between printers or revisions**, and always unpack on native Linux/WSL ext4 (not `/mnt/c`
NTFS, which breaks `rootfs` device nodes and `fakeroot` inode tracking):

```bash
python3 tools/unpack.py work/s4u16k_v1.5.9.bin  work/s4u16k_v159  --extract-fs
python3 tools/unpack.py work/s4u16k_v1.5.7B.bin work/s4u16k_v157B --extract-fs
python3 tools/unpack.py work/s4u12k_v1.5.3.bin  work/s4u12k_v153  --extract-fs
python3 tools/unpack.py work/s4u12k_v1.5.4B.bin work/s4u12k_v154B --extract-fs
```
This creates `<work>/manifest.json`, `<work>/raw/*.bin` and `<work>/fs/<volume>/` (the stock `customer` volume
and `rootfs`, whose `lib/` is the glibc 2.28 the library is linked against).
Sanity checks (optional):
* `python3 tools/pack.py <work> out/check.bin` must reproduce the stock md5.
* `python3 tools/analysis/check_addrs.py` verifies all 906 signature words across all 4 unpacked `chitu` binaries.

## 3. Password
```bash
tools/mkshadow.sh work/s4u12k_v154B   # any unpacked work/<target> dir; writes mods/customer/mod/shadow (git-ignored)
```
This is the telnet root password **and** the dashboard login. A flash always installs the password of the
image, so build every image with the password you want.

## 4. Library only (fast loop)
```bash
WORK=work/s4u12k_v154B AA=1 tools/build_sgtap.sh   # -> build/sgtap/libsgtap.so and libsgtap.stripped.so
```
Zero compiler warnings is the rule. The script also checks that no symbol needs a glibc newer than 2.28.

## 5. Image (target auto-detected from `$WORK`)
```bash
WORK=work/s4u16k_v159  VARIANT=normal tools/build_mod.sh <number>_<name>_16k_revA_normal
WORK=work/s4u16k_v157B VARIANT=normal tools/build_mod.sh <number>_<name>_16k_revB_normal
WORK=work/s4u12k_v153  VARIANT=normal tools/build_mod.sh <number>_<name>_12k_revA_normal
WORK=work/s4u12k_v154B VARIANT=normal tools/build_mod.sh <number>_<name>_12k_revB_normal
```
* `tools/targets.py` strictly verifies 5 identity fields (`chitu` SHA-256, stock MD5/size, `cbd_board_name`,
  `#upgrade_bin_version`) and emits `/customer/mod/TARGET` plus the target compile flags (`-DSGTAP_TARGET_*`).
* `VARIANT=normal` (everyday line, includes Multi Exposure) or `aa` (same code plus the experimental display tools).
* Steps: copy the stock customer volume + the overlay `mods/customer/`, add the library and `sgcam`, apply
  `tools/patch_cpu.py` (all 4 targets), `mkfs.ubifs` with the stock parameters, pack with `--only customer`,
  unpack the result again and diff it against what was built.
* Output: `out/<name>/ChituUpgrade.bin` and `out/<name>/MD5SUMS`.
* Optional switches: `RELEASE=1` (uses `mods/release/shadow`, a password file you create, instead of the dev password),
  `CPU_PATCH=0` (leave the stock busy loops of the UI thread), `CPU_UI_MS=<ms>`.
* The image header shows `build <number> · mod <version>` taken from the name and `mods/customer/mod/VERSION`.
* Windows users who only want to build a ready-to-flash image from their stock `.bin` can also use the standalone
  **Saturn 4 Ultra CFW Builder** (`SGPATCH1` delta engine, see `README.md`).
  *Advanced* (in card 2): **own customer.ubifs** builds the next step from your own `build/customer.ubifs`
  instead of the release patch (works without bundled patches: models from `tools/targets.py`, stock image
  checked by size, md5, script header and chunk CRC). **System partitions** (opt-in checkbox): also a kernel
  uImage and/or a rootfs UBIFS. Same rules as `tools/pack.py --allow-system`: never boot chain, layout or
  U-Boot env; a kernel must be a valid uImage no larger than the stock one (the 16K V1.5.9 kernel already
  fills its 0x1fc1e0-byte `bootcmd` read exactly) and only KERNEL is written, RECOVERY keeps the stock kernel
  (`bootcmd` boots it when the new uImage fails its CRC). Recovery for anything else: stock USB stick.
* CLI equivalent: `python3 tools/pack.py work/<t> out/x.bin --only customer,kernel --allow-system
  --replace customer=build/customer.ubifs --replace kernel=<uImage>`.

## 6. Flash
1. FAT32 USB stick with **no** `ChituUpgrade.bin` on it yet; copy the new one to its root.
2. **Compare the md5 of the file on the stick** with `out/<name>/MD5SUMS` (`md5sum` on Linux, `Get-FileHash` on
   Windows). The printer does not verify the data.
3. Printer off → insert the stick → power on → wait for the automatic restart → remove the stick.
4. Open `http://<printer-ip>/` and log in with the password from step 3.

## 7. Recovery
* Flash the official stock `ChituUpgrade.bin` the same way (keep your downloaded copy!).
* While the dashboard still works: Settings → Return to stock firmware (verifies the cached stock image, arms
  U-Boot's own updater; needs an idle, homed printer, heating off, no stick; **never cut the power while the
  update bar is shown**; then power-cycle with the switch).
* Without the app: `touch /customer/mod/sgtap_disable` over telnet and reboot disables the library.

## Troubleshooting
* `work/fs/rootfs/lib` missing → run the unpack with `--extract-fs`.
* `mods/customer/mod/shadow missing` → run `tools/mkshadow.sh`.
* `kernel 4.9: UBIFS fmt_version` errors → do not change `tools/build_volume.py`; it refuses wrong parameters.
* After flashing, the dashboard shows the old page → the browser cached it; hard reload.

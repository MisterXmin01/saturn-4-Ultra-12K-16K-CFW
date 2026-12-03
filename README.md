# saturn-4-Ultra-12K-16K-CFW – open firmware mod for Elegoo Saturn 4 Ultra (12K & 16K)

An unofficial, **customer-volume-only** firmware modification for **Elegoo Saturn 4 Ultra 12K and 16K** printers (SigmaStar SSC011A / SSD202D, Infinity2M, app `chitu`), forked from `saturn4-fw` to support **multiple printer models and board revisions** with **automatic firmware target detection** in the build system.

It adds a web dashboard served by the printer itself and print-quality tools that the stock firmware does not have. It is installed with the normal **USB firmware update**, and it can be removed the same way.

**Everything runs inside the printer.** There is no app, driver or program to install on a computer, phone or tablet: open the dashboard in an ordinary web browser, from any device on the same network (PC, Mac, Linux, Android, iOS), at `http://<printer-ip>/`.

> **Not affiliated with, endorsed or supported by Elegoo.** This repository contains **no Elegoo firmware**: you provide the official firmware for your exact printer/revision and build the image on your own computer. Use it at your own risk (GPL-3.0-or-later, no warranty). Read [Safety](#safety) first.

---

## Quick Start — Windows App (No Linux / WSL Required)

Download **`Saturn4Ultra-CFW-Builder.exe`** from the [**Latest GitHub Release**](https://github.com/Patrykvel/saturn-4-Ultra-12K-16K-CFW/releases/latest):

![Saturn 4 Ultra CFW Builder (Windows)](docs/screenshots/windows_builder.jpg)

1. Open `Saturn4Ultra-CFW-Builder.exe` and enter your printer's IP (or click **Auto-Discover LAN**).
2. The app inspects your board revision, downloads & verifies your printer's own cached stock firmware, and builds a verified customer-only `ChituUpgrade.bin` in seconds.
3. Click **Copy to USB & Verify MD5** to write to a FAT32 USB stick with automatic read-back MD5 verification.
4. Flash via USB, unplug the stick, and perform a **full physical power cycle** (power switch OFF, then ON).
5. Open `http://<printer-ip>/` in your browser (initial password: `saturn4` — change it immediately under **Account → Change password**).

> **Already on CFW?** Future updates can be installed directly over Wi-Fi via **Settings → Update CFW…** using `cfw_update_<target>.tar.gz` from the release page (no USB stick needed; keeps your password and settings).
>
> **Have an unsupported revision (e.g. future 16K Rev B)?** Click **Dump Stock Firmware & Report (for Porting)** inside the Windows app and attach the dump to a GitHub Issue.

---

## Supported printers & firmware revisions

All supported printers share the same feature set (only the 16K has a built-in vat heater). The build pipeline (`tools/targets.py`) automatically detects the exact model and board revision from your unpacked stock firmware and rejects unknown or mismatched images.

| Printer & Board Revision | Stock FW | `cbd_board_name` | Stock `.bin` MD5 | Status |
|---|---|---|---|---|
| **Saturn 4 Ultra 16K (Rev A)** | `V1.5.9` | `zhinengpai-3dbs009` | `2fa5c763a49e565b963ec0cf87704762` | **Supported** (built-in vat heater) |
| **Saturn 4 Ultra 12K (Rev B)** | `V1.5.3B` | `zhinengpai-3ds006s` | `ebb687338eac8230fda5edb4164245b9` | **Supported** (UV on FPGA PWM 0) |
| **Saturn 4 Ultra 12K (Rev A)** | `V1.5.3` | `zhinengpai-3ds006` | `4d4c681251e0639aa9abee708ccb9b5c` | **Supported** (UV on SoC PWM0) |
| **Saturn 4 Ultra 16K (Rev B)** | *(planned)* | *(TBD)* | *(TBD)* | **Planned** — submit a [`board-report/`](board-report/) |

> **Never cross-flash images between models or revisions!** For example, 12K Rev A drives the UV lamp on SoC PWM0 while 12K Rev B drives it on FPGA PWM 0 — flashing the wrong revision leaves the UV lamp off. Always build from **your own printer's** stock firmware.

---

## Screenshots

The dashboard in the dark theme (default) and the light theme, during a print with the camera live view on:

![Dashboard, dark theme](docs/screenshots/dashboard_dark.png)

![Dashboard, light theme](docs/screenshots/dashboard_bright.png)

---

## What it does

All settings are made in a dashboard at `http://<printer-ip>/` (reading is open, anything that changes the printer needs the printer password).

| Area | Features |
|---|---|
| **Live Layer Preview** | Real-time preview of the currently printing layer directly in the Status card (streaming RLE downsampler, zero extra RAM/flash wear), **Layer / 3D** toggle, full-plate zoom modal, and exact lit cross-section area (`cm²` & `%`) |
| **Force** | Live build-plate force (grams), per-print CSV job logs, calibration wizard, auto-tare, peel peak per layer (`16K` UART `/dev/ttyS1`, `12K` native `/dev/cs1237_device` 40 Hz with spike filter) |
| **Waits** | *Dynamic wait* (start exposure as soon as resin settles, configurable down to `0.6 s` min wait before/after, global layer switch), *gauge sync*, *Wait & heat* *(16K only)* |
| **Exposure & Resin Profiles** | Mid-print-safe *Manual Exposure* override, *Resin Profiles* per layer thickness with optional bottom/normal **max wait before print** (fully decouples wait times from slicer settings), Z monitor, *Multi Exposure* (independent UV times per screen quadrant on both `11520×5120` 12K and `15120×6230` 16K) |
| **Tilt** | Custom tilt speeds, two-stage release/return fix, *Dynamic lift* (starts safely from the lowest speed and ramps up while peel force stays below the limit), slow layers per file, tilt-move test tool |
| **Heating & Mixing** | Z-axis **Resin Mixing** on all models; vat pre-heat & heating during print *(16K only)* |
| **Camera & Files** | On-demand live view (`sgcam`, RTSP → fragmented MP4, idle by default) and 64-bit **>2 GB** dashboard file upload (`.ctb`/`.goo`) |
| **Performance & Set-up** | CPU usage patch (`patch_cpu.py`, idle/print UI-loop sleep control + low-resin resume fix), **Flex Plate** (`+3.0 mm`) compensation, machine-settings CRC editor & backups, per-file settings profiles |
| **Safety & Ops** | Standalone Windows CFW Builder (`.exe`), Wi-Fi **WebGUI CFW updater** (`Settings → Update CFW…` with target/board/MD5 checks & auto-backups), opt-in **Telnet (port 23)** switch in Developer (OFF by default), automatic read-only stock firmware fetcher (`tools/fetch_stock.py`), password login, print alert pop-ups (foreign matter, resin level, probe/level/home failures), job history, *Return to stock firmware* button, per-module kill switches |

The full documentation of every function (with screenshots) is [`docs/user_manual.html`](docs/user_manual.html).

---

## How it works (short)

* `mods/src/sgtap/` – **`libsgtap.so`**, an `LD_PRELOAD` library loaded into the stock `chitu` app, plus `sgcam` (camera relay).
  * `sgaddr.h` holds per-target addresses, offsets, hardware capability flags (`SG_HAS_HEATER`, `SG_GAUGE_CS1237`, `SG_TILT_PORTED`, `SG_UISLEEP`), and code-word signature tables (`*_sig[]`), verified against stock binaries by `tools/analysis/check_addrs.py`.
  * On **16K**, `sgtap.c` passively taps the strain-gauge UART (`/dev/ttyS1`). On **12K**, it passively taps the kernel CS1237 ADC driver (`/dev/cs1237_device`, 40 Hz, PGA 128) with the same single-sample spike filter (`|delta| > 200000`) used by stock `chitu`.
  * Every memory-patching module verifies its exact machine-code signature words at startup and disables itself cleanly if anything differs.
* `mods/customer/` – files merged into the printer's `/customer` volume: start hook (`app0.sh`, `mod/hook.sh`), dashboard page (`mod/www/index.html`), helper service (`sgwebd.tcl`, Jim Tcl), boot guard (`machguard.tcl`), target metadata (`mod/TARGET`), and parameterized `stock_restore.sh`.
* `tools/` – `targets.py` (strict 5-field auto-detector), `unpack.py` / `pack.py` / `build_volume.py`, cross-build scripts (`build_mod.sh`, `build_sgtap.sh`, `build_sgcam.sh`), `analysis/check_addrs.py`, RE helpers, and telnet runner (`tsh.py`).

Only the `customer` UBI volume is replaced. Bootloader, partition layout, kernel, and root filesystem stay stock. More details: [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) and [`docs/port_12k.txt`](docs/port_12k.txt).

---

## Requirements

* A supported Saturn 4 Ultra 16K or 12K running one of the stock firmwares listed in the table above.
* **The image must be built from YOUR printer's exact stock firmware.** Check your printer's firmware version and board revision first (use the read-only report in [`board-report/`](board-report/)).
* Linux or WSL2 (native ext4 filesystem — do not unpack firmware on `/mnt/c` NTFS), with `arm-linux-gnueabihf-gcc`, `fakeroot`, `mtd-utils` (`mkfs.ubifs`), Python 3, and `ubi_reader` (`tools/setup_env.sh` checks/installs dependencies).
* A FAT32 USB stick.

---

## Build and flash

### 0. Get your printer's exact stock `ChituUpgrade.bin` (read-only, no mods needed)

The stock `chitu` app serves the printer's filesystem read-only on port `3030`. Any printer that has ever installed an official Wi-Fi OTA update already has its exact stock `ChituUpgrade.bin` cached on eMMC at `/media/mmcblk0p1/ChituUpgrade.bin`. You can pull and verify it directly over your LAN with one command (zero changes on the printer):

```bash
python3 tools/fetch_stock.py <printer-ip>
```

*(You can also download it in a web browser at `http://<printer-ip>:3030/media/mmcblk0p1/ChituUpgrade.bin`. If the file is not present yet on a brand-new printer that never ran an OTA update, run an official OTA update from the printer's screen first, or request the official package for your exact revision from Elegoo Support — `fetch_stock.py` will still identify your exact board/firmware from `/customer/resources/chitu`.)*

### 1. Unpack, set password, and build

```bash
# 1. Unpack your printer's official stock firmware into work/<dir> (native Linux/WSL ext4)
python3 tools/unpack.py work/s4u12k_revB_V1.5.3B.bin work/s4u12k_v153B --extract-fs   # 12K Rev B
# or:
python3 tools/unpack.py work/s4u12k_revA_V1.5.3.bin  work/s4u12k_v153  --extract-fs   # 12K Rev A
python3 tools/unpack.py work/s4u16k_revA_V1.5.9.bin  work/s4u16k_v159  --extract-fs   # 16K Rev A

# 2. Create YOUR root / dashboard password once (stored in git-ignored mods/customer/mod/shadow)
tools/mkshadow.sh work/s4u12k_v153B   # or work/s4u12k_v153 / work/s4u16k_v159

# 3. Build — tools/build_mod.sh auto-detects the target, flags, C profile, and stock restore metadata
WORK=work/s4u12k_v153B VARIANT=normal tools/build_mod.sh 1_mod_12k_revB_normal
WORK=work/s4u12k_v153  VARIANT=normal tools/build_mod.sh 2_mod_12k_revA_normal
WORK=work/s4u16k_v159  VARIANT=normal tools/build_mod.sh 3_mod_16k_revA_normal

# 4. Note the MD5 checksum of the generated image
cat out/1_mod_12k_revB_normal/MD5SUMS
```

Optional sanity checks:
```bash
python3 tools/targets.py list                 # list all registered printer/revision targets
python3 tools/analysis/check_addrs.py         # verify all 379 signature words across all unpacked binaries
```

Copy `out/<build>/ChituUpgrade.bin` to the root of a FAT32 USB stick, **verify the MD5 of the file on the stick** against `MD5SUMS`, power the printer on with the stick inserted, wait for the automatic restart, and remove the stick. Details and troubleshooting: [`docs/BUILDING.md`](docs/BUILDING.md).

The printer does not verify update data (U-Boot's `crccheck` is a no-op), so an unchecked copy error can corrupt the app volume. Always compare MD5 checksums on the USB stick before flashing.

---

## Safety

* **Never open the printer or touch UART/JTAG/NAND.** The only entry and recovery path is the official USB update. Keep your printer's original stock `ChituUpgrade.bin` handy on a USB stick.
* **Never cross-flash between 12K and 16K or between Rev A and Rev B.**
* The build tools refuse to replace CIS, IPL, IPL_CUST, or U-Boot chunks. Do not weaken `tools/pack.py`.
* The dashboard's *Return to stock firmware* button uses one `fw_setenv` (`EMMCUpgradeEnable`) and is the only place that may.
* Telnet (root, port 23) is protected by the password you choose in `tools/mkshadow.sh`. Keep the printer on a trusted LAN (the stock web server on port 3030 serves files read-only without authentication).
* A soft reboot can raise a false strain-gauge self-check error; after replacing `libsgtap.so`, use the **physical power switch**.

---

## Adding another board revision

If your Saturn 4 Ultra (e.g. **16K Rev B** or another 12K/16K firmware build) is not listed in `python3 tools/targets.py list`, run the read-only survey script in [`board-report/`](board-report/) and open an issue with its output (see [`docs/board_compat.txt`](docs/board_compat.txt)). Do not flash an image built for a different revision.

---

## License

GPL-3.0-or-later, see [`LICENSE`](LICENSE). The mod is a separate work loaded alongside Elegoo's proprietary app; it does not include any Elegoo code or assets.

# saturn-4-Ultra-12K-16K-CFW – open firmware mod for Elegoo Saturn 4 Ultra (12K & 16K)

An unofficial, **customer-volume-only** firmware modification for **Elegoo Saturn 4 Ultra 12K and 16K** printers (SigmaStar SSC011A / SSD202D, Infinity2M, app `chitu`), forked from `saturn4-fw` to support **multiple printer models and board revisions** with automatic hardware/firmware detection.

It adds a full web dashboard served directly by the printer along with print-quality, monitoring, and safety tools that the stock firmware does not have. Everything runs inside the printer: open `http://<printer-ip>/` from any web browser on your local network (PC, Mac, Linux, Android, iOS).

> **Not affiliated with, endorsed or supported by Elegoo.** This repository contains **no Elegoo firmware** — the CFW image is built locally from your own printer's stock firmware. Use at your own risk (GPL-3.0-or-later, no warranty). Read [Safety](#safety) before flashing.

---

## Quick Start — Windows App (Recommended, No Linux / WSL Needed)

Download **`Saturn4Ultra-CFW-Builder.exe`** from the [**Latest GitHub Release**](https://github.com/Patrykvel/saturn-4-Ultra-12K-16K-CFW/releases/latest):

![Saturn 4 Ultra CFW Builder (Windows)](docs/screenshots/windows_builder.jpg)

1. Run **`Saturn4Ultra-CFW-Builder.exe`** and enter your printer's IP address (or click **Auto-Discover LAN**).
2. Click **Connect & Check** — the app performs a read-only probe of your printer's model, board revision, and stock firmware version.
3. Click **Download Stock & Build CFW** — it downloads and verifies your printer's own cached stock firmware (saving a backup copy on your PC) and builds a verified, customer-volume-only `ChituUpgrade.bin` in seconds. *(Offline mode is also available via **Local Stock .bin…**.)*
4. Insert a **FAT32** USB stick, select it in the app, and click **Copy to USB & Verify MD5** — the app writes `ChituUpgrade.bin`, flushes buffers, and reads the file back from the USB stick to guarantee a 100% MD5 match.
5. Safely eject the USB stick, flash it on the printer, unplug the stick, and perform a **full physical power cycle** (power switch OFF, then ON).
6. Open `http://<printer-ip>/` in your browser. **Initial password:** `saturn4` — change it immediately under **Account → Change password**.

*(If a brand-new printer has never run an official Wi-Fi OTA update yet and has no cached stock image on eMMC, run an official OTA update from the printer screen first, or use **Local Stock .bin…** with the official image for your exact revision.)*

### Updating CFW Over Wi-Fi (Already on CFW)

Once CFW is installed, you no longer need a USB stick for updates:

1. Download **`cfw_update_<your_target>.tar.gz`** (~270 KB) from the [**Latest GitHub Release**](https://github.com/Patrykvel/saturn-4-Ultra-12K-16K-CFW/releases/latest).
2. In the printer WebGUI, open **Settings → Update CFW…** and select the `.tar.gz` file.
3. The printer verifies idle state, exact target/board/stock-version match (blocks cross-flashing), and every file's MD5, creates an automatic backup, and updates in place while **keeping your password and all settings/profiles**.

---

## Supported printers & firmware revisions

All supported printers share the same feature set (only the 16K has a built-in vat heater). Both the Windows app and the Linux build pipeline (`tools/targets.py`) automatically detect the exact model and board revision and reject unknown or mismatched images.

| Printer & Board Revision | Stock FW | `cbd_board_name` | Stock `.bin` MD5 | Status |
|---|---|---|---|---|
| **Saturn 4 Ultra 16K (Rev A)** | `V1.5.9` | `zhinengpai-3dbs009` | `2fa5c763a49e565b963ec0cf87704762` | **Supported** (built-in vat heater, SoC UV PWM0) |
| **Saturn 4 Ultra 16K (Rev B)** | `V1.5.7B` | `zhinengpai-3dbs009s` | `769c9b1068e9c6d71318a1c49b72208d` | **Supported** (built-in vat heater, FPGA UV PWM 0) |
| **Saturn 4 Ultra 12K (Rev A)** | `V1.5.3` | `zhinengpai-3ds006` | `4d4c681251e0639aa9abee708ccb9b5c` | **Supported** (SoC UV PWM0) |
| **Saturn 4 Ultra 12K (Rev B)** | `V1.5.4B` | `zhinengpai-3ds006s` | `aefc7970734a940e05863824bade1987` | **Supported** (FPGA UV PWM 0) |

> **Never cross-flash images between models or revisions!** For example, 12K Rev A drives the UV lamp on SoC PWM0 while 12K Rev B drives it on FPGA PWM 0 — flashing the wrong revision leaves the UV lamp off. Always build from **your own printer's** stock firmware.

---

## What it does

All settings are controlled from the web dashboard at `http://<printer-ip>/` (viewing is open; any write requires your printer password). Every feature starts **OFF by default** so a fresh install behaves like stock until you enable what you want.

### Print Controls (Web Dashboard)

#### Resin & Heating
* **Resin mixing** — Automated Z-axis build-plate stirring cycle before printing (configurable duration and Z travel range, e.g. `10 min · Z 3–33 mm`) to mix settled resin pigments on all 12K and 16K models.
* **Vat heating** *(16K only)* — Pre-heat the resin vat before printing and maintain target resin temperature during prints, including *Wait & heat*.

#### Exposure & Resin Profiles
* **Manual Exposure** — Override bottom and normal layer exposure times before a print or safely **live mid-print** without re-slicing.
* **Resin profile** — Save and switch reusable per-resin, per-layer-thickness profiles (storing exposure times and optional bottom/normal **max wait before print**, decoupling wait times from slicer files; accepts both `.` and `,` decimals).
* **Multi Exposure** — Run independent UV exposure times per screen quadrant in a single calibration print on both `11520×5120` (12K) and `15120×6230` (16K) screens.

#### Cooling
* **Cooling Fan** — Manual UV/cooling fan speed controller (`20–100%` while printing, `0%` idle) driven at **25 kHz ultrasonic PWM** to eliminate 200 Hz coil whine, with automatic `100%` spin-up kickstart and a 10 s idle test mode (OFF = stock `100%`).

#### Tilt, Wait & Peel Automation
* **Tilt Custom Speed** — Independent two-stage tilt release and return speeds (`deg/s`) for the first `N` base/transition layers vs. normal layers, active in **both Normal and Fast print modes**, plus a fix for stock two-stage release/return speed behavior and a tilt-move test tool.
* **Dynamic wait** — Monitors live strain-gauge force after the plate lowers and starts UV exposure as soon as resin flow settles below your force-change threshold (e.g. `g` over `s`, down to `0.6 s` minimum wait), with a layer-`N` switch for separate bottom vs. normal thresholds and *gauge sync*.
* **Dynamic lift** — Closed-loop peel-force speed control (works in Normal and Fast modes): tracks peak peel force on every layer against high/low gram limits (e.g. `2000 g` / `1500 g`) and automatically steps tilt speed down (e.g. `−20%`) on heavy pulls or ramps it back up (`+5%`) when peel force stays safely below the limit.
* **Dynamic Tilt** — Adaptive tilt-angle peel control: shortens the vat tilt stroke per layer as soon as the strain gauge confirms clean separation instead of always tilting the full `140°`. Configurable minimum normal angle (e.g. `40°`), base-layer floor (e.g. `110°`), sliding force-stability window (e.g. `12° / 6 g`), and optional live-layer geometry gate so rear hinge-side parts always release safely.
* **Slow layers & Beep before slow layers** — Mark specific layer ranges per print file (e.g. heavy cross-sections or support transitions) to automatically drop to slow tilt speeds, with an optional audible beep alert before slow layers begin.

### Monitoring, Dashboard & Safety

| Area | Features |
|---|---|
| **Live Layer Preview** | Real-time preview of the currently printing layer in the Status card (streaming RLE downsampler, zero extra RAM/flash wear), **Layer / 3D** toggle, full-plate zoom modal, exact lit cross-section area (`cm²` & `%`), exposure tooltip, and live layer cycle time |
| **Force & Telemetry** | Live build-plate force (grams), per-print CSV job logs, calibration wizard, auto-tare, peel peak per layer (`16K` UART `/dev/ttyS1`, `12K` native `/dev/cs1237_device` 40 Hz with spike filter), Z-axis height monitor |
| **Camera & Files** | On-demand live camera view (`sgcam`, RTSP → fragmented MP4, idle by default) and 64-bit **>2 GB** dashboard file upload (`.ctb`/`.goo`) |
| **Performance & Set-up** | CPU usage patch (`patch_cpu.py`, idle/print UI-loop sleep control + low-resin resume fix), **Flex Plate** (`+3.0 mm`) compensation, machine-settings CRC editor & rolling backups, full settings snapshots & per-file profiles |
| **Safety & Ops** | Standalone Windows CFW Builder (`.exe`), Wi-Fi **WebGUI CFW updater** (`Settings → Update CFW…`), opt-in **Telnet (port 23)** switch in Developer (OFF by default), print alert pop-ups (foreign matter, resin level, probe/level/home failures), job history, *Return to stock firmware* button, per-module kill switches |

Full documentation of every feature (with screenshots): [`docs/user_manual.html`](docs/user_manual.html).

---

## Dashboard Screenshots

The dashboard in the dark theme (default) and the light theme, during a print with the camera live view on:

![Dashboard, dark theme](docs/screenshots/dashboard_dark.png)

![Dashboard, light theme](docs/screenshots/dashboard_bright.png)

---

## Safety

* **Customer-volume-only by default:** Only the `/customer` UBI volume is replaced. Bootloader (CIS, IPL, IPL_CUST, U-Boot), partition layout and U-Boot settings are never touched (`tools/pack.py` and the Windows builder refuse them). Kernel and root filesystem stay stock unless you opt in (`pack.py --allow-system` / the builder's *System partitions* checkbox, see `docs/BUILDING.md`); the stock USB image still recovers the printer.
* **Never open the printer or touch UART/JTAG/NAND.** The only entry and recovery path is the official USB update. Keep your printer's original stock `ChituUpgrade.bin` backup handy on a USB stick.
* **Never cross-flash between 12K and 16K or between Rev A and Rev B.**
* **Always verify MD5 on the USB stick before flashing:** U-Boot's `crccheck` is a no-op, so a corrupt USB copy can break the app volume. The Windows app's **Copy to USB & Verify MD5** button checks this automatically.
* **Always perform a full physical power cycle after flashing** (power switch OFF, then ON) — a soft reboot after replacing `libsgtap.so` can trigger a false strain-gauge self-check error.
* **Telnet (port 23) is OFF by default.** You can turn it on or off anytime from the **Developer** card (protected by your printer password). Keep the printer on a trusted LAN (the stock web server on port `3030` serves files read-only without authentication).
* **Return to stock:** Use **Settings → Return to stock firmware** (verifies the cached stock image on eMMC and arms U-Boot's stock recovery — the only place `fw_setenv EMMCUpgradeEnable` is used), or flash your backed-up stock `ChituUpgrade.bin` from a FAT32 USB stick.

---

## Adding another board revision

Have a Saturn 4 Ultra that isn't listed yet (for example a newer board revision or stock firmware build)? **Do not flash an image built for a different revision.** Instead, help us add native support:

### Option 1 — Easiest (using the Windows App)
1. Download and open **`Saturn4Ultra-CFW-Builder.exe`** from the [**Latest GitHub Release**](https://github.com/Patrykvel/saturn-4-Ultra-12K-16K-CFW/releases/latest).
2. Enter your printer's IP (or click **Auto-Discover LAN**) and click **Connect & Check**.
3. When the app detects an unsupported revision, click **Dump Stock Firmware & Report (for Porting)**.
   - This is **100% read-only** — nothing on the printer is modified.
   - It saves the untouched stock firmware (`ChituUpgrade_<board>_<ver>.bin`), `board_report_<board>_<ver>.txt`, and `CHECKSUMS.txt` to a folder of your choice.
4. Open a [GitHub Issue](https://github.com/Patrykvel/saturn-4-Ultra-12K-16K-CFW/issues) attaching `board_report_*.txt` (and let us know you have the dumped stock firmware ready for porting).

### Option 2 — Command line (Linux / macOS / Python)
Run the read-only survey script in [`board-report/`](board-report/) and open a GitHub Issue with its output (see [`docs/board_compat.txt`](docs/board_compat.txt)).

---

## Building from source (Linux / WSL2 — Developers & Advanced Users)

### Architecture overview
* `mods/src/sgtap/` – **`libsgtap.so`** (`LD_PRELOAD` into stock `chitu`) + `sgcam` (camera relay). Per-target addresses, offsets, capability flags (`SG_HAS_HEATER`, `SG_GAUGE_CS1237`, `SG_UISLEEP`), and code signature tables live in `sgaddr.h` and are verified by `tools/analysis/check_addrs.py`.
* `mods/customer/` – overlay merged into `/customer`: `app0.sh`, `mod/hook.sh`, `mod/www/index.html`, `mod/sgwebd.tcl`, `mod/cfw_update.sh`, `mod/machguard.tcl`, `mod/TARGET`, and `mod/stock_restore.sh`.
* `tools/` – `targets.py`, `fetch_stock.py`, `unpack.py`, `pack.py`, `build_volume.py`, `build_mod.sh`, `delta.py`, `build_release_patches.py`, and `win_builder/` (Windows GUI + PyInstaller packager).

More details: [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`docs/BUILDING.md`](docs/BUILDING.md), and [`docs/port_12k.txt`](docs/port_12k.txt).

### Requirements (Linux / WSL2 on native ext4 — never `/mnt/c` NTFS)
`arm-linux-gnueabihf-gcc`, `fakeroot`, `mtd-utils` (`mkfs.ubifs`), Python 3, and `ubi_reader` (`tools/setup_env.sh` checks/installs dependencies).

### Build commands

```bash
# 0. Pull & verify your printer's exact stock ChituUpgrade.bin over LAN (read-only)
python3 tools/fetch_stock.py <printer-ip>

# 1. Unpack stock firmware into work/<dir> (native Linux/WSL ext4)
python3 tools/unpack.py work/s4u12k_v1.5.4B.bin work/s4u12k_v154B --extract-fs   # 12K Rev B
python3 tools/unpack.py work/s4u12k_v1.5.3.bin  work/s4u12k_v153  --extract-fs   # 12K Rev A
python3 tools/unpack.py work/s4u16k_v1.5.9.bin  work/s4u16k_v159  --extract-fs   # 16K Rev A
python3 tools/unpack.py work/s4u16k_v1.5.7B.bin work/s4u16k_v157B --extract-fs   # 16K Rev B

# 2. Create YOUR root / dashboard password once (stored in git-ignored mods/customer/mod/shadow)
tools/mkshadow.sh work/s4u12k_v154B   # or work/s4u12k_v153 / work/s4u16k_v159 / work/s4u16k_v157B

# 3. Build — outputs BOTH ChituUpgrade.bin (USB) and cfw_update_<target>.tar.gz (WebGUI)
WORK=work/s4u12k_v154B VARIANT=normal tools/build_mod.sh 1_mod_12k_revB_normal
WORK=work/s4u12k_v153  VARIANT=normal tools/build_mod.sh 2_mod_12k_revA_normal
WORK=work/s4u16k_v159  VARIANT=normal tools/build_mod.sh 3_mod_16k_revA_normal
WORK=work/s4u16k_v157B VARIANT=normal tools/build_mod.sh 4_mod_16k_revB_normal

# 4. Verify checksums & signature tables
cat out/1_mod_12k_revB_normal/MD5SUMS
python3 tools/targets.py list
python3 tools/analysis/check_addrs.py
```

### Building the Windows `.exe` release
1. On Linux/WSL (with a generic public password in git-ignored `mods/release/shadow`), generate verified `SGPATCH1` delta patches for all unpacked targets:
   ```bash
   python3 tools/build_release_patches.py --release-tag v1.2.0 --release 1 --default-password-hint "saturn4 (change in WebGUI after first login)"
   ```
2. On Windows (or via `.github/workflows/build-windows-app.yml`):
   ```powershell
   pip install customtkinter pyinstaller
   python tools/win_builder/build_exe.py --patches build/win_patches --out dist
   ```

---

## License

GPL-3.0-or-later, see [`LICENSE`](LICENSE). The mod is a separate work loaded alongside Elegoo's proprietary app; it does not include any Elegoo code or assets.

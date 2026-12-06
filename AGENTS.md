# Instructions for AI Agents (`saturn-4-Ultra-12K-16K-CFW`)

## Context & Token Optimization Rules (Mandatory)

1. **Session handoff (`STATUS.md`):** Always read [`STATUS.md`](STATUS.md) at the start of every new session, and automatically update [`STATUS.md`](STATUS.md) on every commit or when finishing a task. **`STATUS.md` (max 80 lines) is the sole progress tracker between sessions** — trim old history to the last 3–5 milestones.
2. **Do not scan binary/build directories & read `docs/` selectively:** Never list, search, or scan `work/`, `build/`, or `out/` unless explicitly instructed by the user. Use `docs/` as the shared architecture and reverse-engineering knowledge base — read specific relevant files on demand (e.g. `docs/ARCHITECTURE.md`, `docs/port_12k.txt`, or subsystem RE notes in `docs/*.txt`) and update `docs/` when adding new RE findings or architectural changes. Avoid reading `docs/manual_src.html` or `docs/user_manual.html` in full unless working on the user manual.
3. **Never read `index.html` in full:** Never read the entire `mods/customer/mod/www/index.html` at once — always search for specific fragments (`grep`) and read only targeted line ranges.
4. **No OpenSpec proposals/subtask folders:** Do **not** create any new OpenSpec proposals, change folders (`openspec/changes/`), spec directories, or subtask templates (`proposal.md`, `design.md`, `tasks.md`) for future features, fixes, or refactors.
   - The single high-level project plan lives in [`openspec/project-plan.md`](openspec/project-plan.md) (update it only when high-level architecture or roadmap invariants change).
   - Track all session-to-session progress, TODOs, and milestones exclusively in [`STATUS.md`](STATUS.md) (max 80 lines).

---

Read [`CLAUDE.md`](CLAUDE.md) first for detailed rules, live-deploy procedures, and C/dashboard coding conventions. Further details live in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md), [`docs/BUILDING.md`](docs/BUILDING.md), and the reverse-engineering notes in `docs/*.txt`.

---

## Hard Safety Constraints (Never Break)

1. **Customer-volume-only modification:** Only the `customer` UBI volume may be replaced. Never modify CIS, IPL, IPL_CUST, U-Boot, partition layout, U-Boot environment layout, kernel (size is hard-coded in `bootcmd`), or `rootfs`. Keep `tools/pack.py` protections intact.
2. **USB update is the only entry & recovery path:** Never suggest opening the printer, UART, JTAG, or NAND dumps.
3. **Always verify MD5 on the USB stick:** U-Boot's `crccheck` is a no-op; compare the MD5 of `ChituUpgrade.bin` on the FAT32 stick with `out/<name>/MD5SUMS` before flashing.
4. **No `fw_setenv`** anywhere except `mods/customer/mod/stock_restore.sh` (`EMMCUpgradeEnable` only).
5. **Never commit secrets or Elegoo files:** Never commit `mods/customer/mod/shadow`, `mods/release/shadow`, passwords in any file/log, or Elegoo binaries (`work/`, `build/`, `out/`, `backups/`, `Saturn4Ultra_OTA/`, `ChituUpgrade*.bin`, `ChituFPGA.bin`).
6. **Never cross-flash between printers or board revisions:** Never flash an image built for one board/firmware revision onto another (`zhinengpai-3dbs009` 16K Rev A, `zhinengpai-3dbs009s` 16K Rev B, `zhinengpai-3ds006` 12K Rev A, or `zhinengpai-3ds006s` 12K Rev B).
7. **Live printer actions require explicit user approval:** Back up replaced files first to `/media/mmcblk0p2/sglog/live_backup_<YYYYMMDD>/`, upload to `<path>.new` via `TPW=<pw> TPUT=local=remote,... python3 tools/tsh.py <ip> '<cmd>'` (needs network access outside the sandbox), verify `md5sum`, atomically `mv` + `sync`. After replacing `libsgtap.so`, perform a full **power cycle** (soft reboot causes a false strain-gauge self-check error). Never store the telnet password in any file or commit.

---

## Repository Architecture (excluding `work/`, `build/`, `out/`)

```text
mods/src/sgtap/      Native ARM C components (linked against printer glibc 2.28)
mods/customer/       Overlay merged into /customer UBI volume
tools/               Firmware unpack/repack, UBIFS builder, cross-build scripts, RE & analysis tools
docs/                ARCHITECTURE.md, BUILDING.md, RE notes (*.txt), user manual sources
board-report/        Read-only board/firmware survey script for comparing hardware revisions
```

### 1. Native C Layer (`mods/src/sgtap/`)
* **`libsgtap.so`** (`sgtap.c` single translation unit `#include`-ing all modules): loaded via `LD_PRELOAD` into `/customer/resources/chitu`. Must stay `fork`/`vfork`-safe; worker threads are started from the writer tick, never at library init.
  * `sgaddr.h` — Per-target address, offset, and hardware capability table (`SGTAP_TARGET_S4U16K_REVA`, `SGTAP_TARGET_S4U16K_REVB`, `SGTAP_TARGET_S4U12K_REVA`, `SGTAP_TARGET_S4U12K_REVB`), auto-selected by `tools/targets.py` → `build_mod.sh` → `build_sgtap.sh` and verified by `tools/analysis/check_addrs.py`.
  * `sgtap.c` — `LD_PRELOAD` hooks (`open`/`read`/`write`/`termios`/`fork`, 64-bit `>2GB` upload fix), serial tap on `/dev/ttyS1` (16K) or direct `/dev/cs1237_device` 24-bit ADC tap (12K, 40 Hz, spike-filtered at `|delta| > 200000`), build switches.
  * `sglog.c` — Per-print CSV datalogger & app log follower (sessions, phases, alerts).
  * `sgweb.c` — Publishes `/tmp/sgweb/live.json` (every 0.5 s), ingests commands from `sgwebd`, tare/auto-tare/calibration `k`.
  * `sgheat.c` — Vat resin heating (16K built-in heater only) & Z-axis resin mixing (16K and 12K).
  * `sgwait.c` — Dynamic wait, Wait & Heat, wait-time tare, 20 Hz wait thread.
  * `sgexpo.c` — Manual exposure override per layer class.
  * `sgtilt.c`, `sgdl.c`, `sgpeel.c` — Custom tilt speeds (Normal + Fast mode via `T_PROFPTR`), two-stage fix, Dynamic Lift (`sgdl.c`), Dynamic Tilt (`sgpeel.c`: 3-mode Geometry Gate + force stability), slow layers, X move (`sgdl.c` and `sgpeel.c` are pure C with host tests `sgdltest.c`, `sgpeeltest.c`).
  * `sglayer.c` — SPI RLE layer tap producing live layer preview and geometry metrics (`cm2`, `ymin`, `ymax`, `zones`) for Dynamic Tilt.
  * `sgfan.c` — Smart UV Fan PWM controller (25 kHz ultrasonic, OFF by default).
  * `sgzmon.c` — Z-axis height monitor & `LEVELS.csv`.
  * `sgmach.c` — Live machine settings struct access & Flex Plate setup.
  * `sgsys.c` — CPU / RAM / storage telemetry.
  * `sgspi.c`, `sgdisp.c`, `sgmx.c`, `sgmxmask.h` — Display/FPGA SPI tap, LCD/fan/UV control, Multi Exposure quadrant masking (compiled with `AA=1` / `-DSGTAP_AA`; replaced by `sgnoaa.c` stubs when `AA=0`).
  * Safety pattern: every memory-patching module validates fixed `*_sig[]` machine-code words at startup and disables itself if any word differs or if `/customer/mod/<module>_disable` exists.
* **`sgcam`** (`sgcam.c`): standalone executable relaying the app's RTSP server (`127.0.0.1:554`) to fragmented MP4 over HTTP (`:8091`), single viewer, idle-by-default.
* **Tests:** Host tests (`sgdltest.c`, `sgpeeltest.c`, `sgmxtest.c`, `sgwtest.c`) and on-printer pty/hardware tests (`sgtest.c`, `sglogtest.c`, `sgspitest.c`, `sgdisptest.c`).

### 2. Customer Volume Overlay (`mods/customer/`)
* `app0.sh` — Runs `machguard.tcl` (max 3 s), launches `chitu` with `LD_PRELOAD=/customer/mod/libsgtap.so` (unless `sgtap_disable` exists), then starts `mod/hook.sh`.
* `mod/hook.sh` — Bind-mounts `mod/shadow` → `/etc/shadow` and `mod/hosts` → `/config/hosts`, installs cloud IP blackhole routes, syncs clock from router HTTP `Date` header (NTP fallback), and supervises `sgwebd.tcl` and `sgcam`.
* `mod/sgwebd.tcl` — Jim Tcl 0.80 service on `:80` (redirect to `:3030`) and `:8080` (authenticated write API, token header `X-SG-Token`, command whitelist, machine-settings backups, password change).
* `mod/www/index.html` — Single self-contained dashboard served by `chitu` on `:3030` (polls `/tmp/sgweb/live.json`, SDCP v3 WebSocket on `:3030`, writes to `:8080`). No external dependencies; check for duplicate element IDs before deploying.
* `mod/machlib.tcl`, `mod/machguard.tcl`, `mod/machwatch.sh` — Validates, patches (with CRC), and backs up `machine_param_ref.bin`.
* `mod/stock_restore.sh` — Verifies cached stock image and sets `EMMCUpgradeEnable=1` for U-Boot recovery.
* `mod/VERSION` — Mod version string displayed in the dashboard header.

### 3. Build, Pack & RE Tooling (`tools/`)
* `targets.py` — Multi-target registry (`s4u16k_revA`, `s4u16k_revB`, `s4u12k_revA`, `s4u12k_revB`) and strict 5-field auto-detector (`chitu` SHA-256, `manifest.json` MD5/size, `script.txt` `cbd_board_name` + `#upgrade_bin_version`). Emits shell config and `/customer/mod/TARGET`.
* `unpack.py` — Splits `ChituUpgrade.bin`, checks chunk CRCs, writes `manifest.json`, `script.txt`, `raw/*.bin`, and extracts UBIFS volumes under `fakeroot` (`--extract-fs`).
* `build_sgtap.sh`, `build_sgcam.sh` — Cross-compile ARM binaries against `$WORK/fs/rootfs/lib` (glibc 2.28) and reject any symbol newer than `GLIBC_2.28` or unversioned undefined symbols.
* `patch_cpu.py` — Binary-patches `chitu` busy loops (UI sleep, camera scan, UDP poll) and low-resin resume bug across all 4 supported stock `chitu` SHA-256 hashes.
* `build_volume.py` — Builds `customer.ubifs` using exact superblock parameters from `raw/customer.bin` (fails if `fmt_version` or parameters mismatch).
* `pack.py` — Repacks `ChituUpgrade.bin` with `--only customer --replace customer=...` while blocking boot-critical chunks.
* `build_mod.sh` — End-to-end build + re-unpack verification (`compare_fs.sh`) + `MD5SUMS` generation.
* `mkshadow.sh` — Generates git-ignored `mods/customer/mod/shadow` (or `mods/release/shadow`) from stock `rootfs/etc/shadow`.

---

## Multi-Printer / Multi-Revision Roadmap & Building (`work/`)

This fork extends upstream (originally **Saturn 4 Ultra 16K Rev A V1.5.9** only) to support **up to 4 hardware/firmware targets** (Rev A and Rev B for both 12K and 16K) with **automatic target detection** in the build system based on unpacked stock firmware identity (`resources/chitu` SHA-256, `manifest.json` MD5/size, and `script.txt` `cbd_board_name` / `#upgrade_bin_version`).

| Target | Printer & Revision | Stock FW | `cbd_board_name` | `work/` dir | Stock `.bin` MD5 | `chitu` SHA-256 | Hardware notes |
|---|---|---|---|---|---|---|---|
| 16K Rev A | Saturn 4 Ultra 16K Rev A | `V1.5.9` | `zhinengpai-3dbs009` | `work/s4u16k_v159` | `2fa5c763a49e565b963ec0cf87704762` (80,371,736 B) | `e91bd45a4688c3435235214064d36be2c24e02dd6fd56c2532f0ed772333f318` | Vat heater, SoC UV PWM0 (`hw_id=0`), 16K LCD (`15120×6230`), `customer` ~30.1 MB (`0x1cb3000`) |
| 16K Rev B | Saturn 4 Ultra 16K Rev B | `V1.5.7B` | `zhinengpai-3dbs009s` | `work/s4u16k_v157B` | `769c9b1068e9c6d71318a1c49b72208d` (80,371,736 B) | `759ff9fcc18863d1f7569eacdd034859d0f291390176c89bbc48e17dcf8ea16b` | Vat heater, FPGA UV PWM0 (`hw_id=4`), 16K LCD (`15120×6230`), `customer` ~30.1 MB (`0x1cb3000`) |
| 12K Rev A | Saturn 4 Ultra 12K Rev A | `V1.5.3` | `zhinengpai-3ds006` | `work/s4u12k_v153` | `4d4c681251e0639aa9abee708ccb9b5c` (86,212,632 B) | `3739edbc588d0cabe34ba29b901ce2fc56b34dec10e51c211d961639363a9c02` | No vat heater, SoC UV PWM0 (`hw_id=0`), 12K LCD (`11520×5120`), `customer` ~35.9 MB (`0x2245000`) |
| 12K Rev B | Saturn 4 Ultra 12K Rev B *(owner's printer)* | `V1.5.4B` | `zhinengpai-3ds006s` | `work/s4u12k_v154B` | `aefc7970734a940e05863824bade1987` (86,212,632 B) | `c4e74ff8cb0ceb3ccdacdde03a910f0b6c349e6c67903ef93185919a237c1629` | No vat heater, FPGA UV PWM0 (`hw_id=4`), 12K LCD (`11520×5120`), `customer` ~35.9 MB (`0x2245000`) |

All stock firmware trees live in `work/` (git-ignored). Always unpack `.bin` images on **native Linux/WSL ext4** (not `/mnt/c` NTFS, which breaks `rootfs` device nodes and `fakeroot` inode tracking):

```bash
python3 tools/unpack.py work/s4u12k_v1.5.3.bin  work/s4u12k_v153  --extract-fs
python3 tools/unpack.py work/s4u12k_v1.5.4B.bin work/s4u12k_v154B --extract-fs
python3 tools/unpack.py work/s4u16k_v1.5.9.bin  work/s4u16k_v159  --extract-fs
python3 tools/unpack.py work/s4u16k_v1.5.7B.bin work/s4u16k_v157B --extract-fs
```

Create the git-ignored root/dashboard password file once (never commit it):

```bash
tools/mkshadow.sh work/s4u12k_v154B   # or work/s4u12k_v153 / work/s4u16k_v159 / work/s4u16k_v157B (writes mods/customer/mod/shadow)
```

`tools/build_mod.sh` uses system `python3`, auto-detects the target from `$WORK` via `tools/targets.py`, writes `/customer/mod/TARGET`, and exports `WORK` (default `work`) to `tools/build_sgtap.sh` and `tools/build_sgcam.sh`.

### Build Commands (Target Auto-Detected from `$WORK`)

```bash
WORK=work/s4u16k_v159  VARIANT=normal tools/build_mod.sh <n>_<name>_16k_revA_normal
WORK=work/s4u16k_v157B VARIANT=normal tools/build_mod.sh <n>_<name>_16k_revB_normal
WORK=work/s4u12k_v154B VARIANT=normal tools/build_mod.sh <n>_<name>_12k_revB_normal
WORK=work/s4u12k_v153  VARIANT=normal tools/build_mod.sh <n>_<name>_12k_revA_normal
```

* **16K Rev A (`s4u16k_revA`, `V1.5.9`) & 16K Rev B (`s4u16k_revB`, `V1.5.7B`):** auto-enable `CPU_PATCH=1`, `MULTIEXPO=1` (`AA=1`), `HAS_HEATER=1`; Rev A drives UV on SoC PWM0 (`hw_id=0`), Rev B drives UV on FPGA PWM0 (`hw_id=4`, read via `SG_DSP_PWM_GET`).
* **12K Rev A (`s4u12k_revA`, `V1.5.3`) & 12K Rev B (`s4u12k_revB`, `V1.5.4B`):**
  * Auto-sets `TARGET_CFLAG` (`-DSGTAP_TARGET_S4U12K_REVA` / `-DSGTAP_TARGET_S4U12K_REVB`), `CPU_PATCH=1`, `MULTIEXPO=1` (`AA=1`), `HAS_HEATER=0`, and target-specific `STOCK_VERSION`/`STOCK_MD5`/`STOCK_SIZE` in `/customer/mod/TARGET` (read by `stock_restore.sh` and `sgwebd.tcl`).
  * Verify all 906 signature words across all 4 binaries with `python3 tools/analysis/check_addrs.py`.
  * **12K hardware notes (see [`docs/port_12k.txt`](docs/port_12k.txt)):**
    * **No built-in vat heater** on 12K (`SG_HAS_HEATER=0`; `sgheat` heater control and Wait & Heat stay off while Z-axis Resin Mixing remains enabled; dashboard still needs UI cleanup to hide unused heating cards).
    * **Strain gauge:** 12K uses `/dev/cs1237_device` (`cs1237.ko`, 40 Hz, PGA 128, spike-filtered at `|delta| > 200000`) instead of `/dev/ttyS1`.
    * **UV PWM routing differs between Rev A and Rev B:** Rev A drives UV on SoC PWM0 (`hw_id=0`), Rev B drives UV on FPGA PWM 0 (`hw_id=4`, read via `SG_DSP_PWM_GET`) — never cross-flash.
    * **Full feature parity:** Tilt (`sgtilt.c`/`sgdl.c`/`sgpeel.c`), 12K display/SPI (`11520×5120`, `sglayer.c`, `sgmx.c`, `sgdisp.c`), `sgfan.c`, and `patch_cpu.py` are all ported to both 12K Rev A and 12K Rev B.
    * **Volume space:** Stock 12K `customer` volume (`0x2245000`, ~35.9 MB) is ~5.8 MB larger than 16K (`0x1cb3000`, ~30.1 MB), leaving ~2.4–3.9 MB free within the `0x2600000` (38 MiB, 305 LEBs) UBI limit.

### Common Build Flags
* `VARIANT=normal` (daily build; includes Multi Exposure unless `MULTIEXPO=0`) or `VARIANT=aa` (adds experimental LCD/UV/fan controls).
* `RELEASE=1` uses `mods/release/shadow` instead of `mods/customer/mod/shadow`.
* `CPU_UI_MS=<ms>` (1–65, default 50; only with `CPU_PATCH=1`).

---

## Hardware & Platform Constraints

* **SoC & OS:** SigmaStar SSC011A / SSD202D (Infinity2M), dual ARM Cortex-A7, ~116 MB usable RAM (`LX_MEM=0x7f00000`), Linux 4.9.84, BusyBox (no `timeout`, `pkill`, or `stat`; `tar -C` applies globally).
* **ABI & Compiler:** Cross-compile with `arm-linux-gnueabihf-gcc` using `-std=gnu11 -U_TIME_BITS -U_FILE_OFFSET_BITS -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -fno-stack-protector -nostdlib -Wl,-z,defs` against target **glibc 2.28** (`$WORK/fs/rootfs/lib`).
  * 32-bit `time_t` and `off_t` are mandatory.
  * Never use `strtol`, `strtoull`, `atoi`, `sscanf`, `scanf` (GCC 15 redirects them to `__isoc23_*`, absent in glibc 2.28).
  * Compiler warnings must stay at zero.
* **NAND & UBIFS:** Identical UBI partition layout on both printers (`rootfs` `0x2C00000`, `miservice` `0xC00000`, `customer` `0x2600000`, `appconfigs` `0x400000`, `parameter` `0x400000`). UBIFS parameters: LEB `126976`, min I/O `2048`, **`fmt_version` 4** (kernel 4.9 cannot mount format 5).
* **eMMC partitions:** `mmcblk0p1` (machine/UI params, cached stock image, Wi-Fi), `mmcblk0p2` (app logs `log1`/`log2`, mod data in `/media/mmcblk0p2/sglog/`), `mmcblk0p3` (print files).
* **Interfaces & Ports:** Strain gauge UART `/dev/ttyS1` (16K) or direct ADC `/dev/cs1237_device` (12K), FPGA/display & tilt driver (SPI), Z stepper (`1/1600 mm/step`); ports `23` (telnet), `80` (redirect), `554` (RTSP camera), `3030` (`chitu` read-only HTTP + SDCP v3 WebSocket), `8080` (`sgwebd.tcl` writes), `8091` (`sgcam` MP4 relay).
* **Kill switches:** `touch /customer/mod/<name>` + power cycle/restart (`sgtap_disable`, `sgwebd_disable`, `sgcam_disable`, `sgheat_disable`, `sgwait_disable`, `sgexpo_disable`, `sgzmon_disable`, `sgmx_disable`, `sgtilt_disable`, `sgmach_disable`, `machguard_disable`, `sguisleep_disable`).

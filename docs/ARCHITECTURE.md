# Architecture

This fork supports **4 Saturn 4 Ultra hardware/firmware targets** (`16K Rev A V1.5.9`, `16K Rev B V1.5.7B`,
`12K Rev A V1.5.3`, and `12K Rev B V1.5.4B`). Per-target virtual addresses, structure offsets, hardware flags,
and code-word signature tables live in `mods/src/sgtap/sgaddr.h` (verified across all 4 `chitu` binaries by
`tools/analysis/check_addrs.py`, 906/906 words). All `chitu` binaries are ARM EABI5 hard-float, stripped,
text base `0x10000` = file offset 0.
The reverse-engineering notes in `docs/*.txt` (including `docs/port_12k.txt` for 12K & Rev B differences)
hold the evidence for each fact.

## The printer in one page
* SoC SigmaStar SSC011A (Infinity2M), Linux 4.9, BusyBox. Storage: NAND with UBI volumes `rootfs`,
  `miservice` (/config), `customer` (/customer), `appconfigs`, `parameter`; eMMC `mmcblk0p1` (machine data:
  `machine_param_ref.bin`, `ui_param_ref.bin`, print history, thumbnails, Wi-Fi), `p2` (app logs `log1`/`log2`,
  `sglog/` = everything this mod writes), `p3` (print files).
* The app starts from `/customer/app0.sh`. The mod's `app0.sh` runs the boot guard, starts
  `chitu` with `LD_PRELOAD=/customer/mod/libsgtap.so` (unless `sgtap_disable` exists), then `mod/hook.sh`.
* Ports: 23 telnet (root, password from `mod/shadow`), 80 redirect to the dashboard, 3030 the app's own web
  server (serves the whole file system read-only, SDCP v3 websocket for status / print control / uploads),
  8080 `sgwebd` (all writes of the mod), 8091 `sgcam` (fragmented MP4 relay), 554 RTSP camera.
* Strain gauge: 16K uses an external MCU board over UART (`/dev/ttyS1`, ~5 Hz); 12K has no UART gauge board
  and reads the CS1237 24-bit ADC directly via `/dev/cs1237_device` (`cs1237.ko`, 40 Hz, PGA 128, spike-filtered
  at `|delta| > 200000`). The display board (LCD + UV) is driven over SPI (`15120x6230` on 16K, `11520x5120` on
  12K), UV PWM is SoC `pwm0` (`hw_id=0`) on Rev A and FPGA PWM0 (`hw_id=4`, read via `SG_DSP_PWM_GET`) on Rev B.
  The tilt (X) motor is a TMC5130/fq6630 driver on SPI, Z is a stepper (1/1600 mm per step). Vat resin heating
  exists only on 16K (`SG_HAS_HEATER=1`; 12K has `SG_HAS_HEATER=0` with Z-axis Resin Mixing enabled).

## Update container and what is replaced
`ChituUpgrade.bin` is a SigmaStar USB-upgrade container: a U-Boot script (<4 KB) plus chunks (payload + 8
hex chars crc32). `tools/unpack.py` splits and verifies it, `tools/pack.py` repacks it bit-identically
(`pack(unpack(stock))` = the stock md5). The mod replaces **only the `customer` UBIFS volume**, built by
`tools/build_volume.py` with the original superblock parameters (LEB 126976, min I/O 2048, fmt_version 4:
kernel 4.9 – never format 5).

## libsgtap (`mods/src/sgtap`)
`sgtap.c` is the entry: it wraps libc calls of the app (open / read / write / termios / fork) and `#include`s
the other files into one translation unit (static, no headers).

| File | Responsibility |
|---|---|
| `sgaddr.h` | per-target addresses, struct offsets, hardware capabilities (`16K Rev A/B`, `12K Rev A/B`), signature tables |
| `sgtap.c` | LD_PRELOAD hooks (`open`/`read`/`write`/`termios`/`fork`, 64-bit `>2GB` upload fix), `/dev/ttyS1` (16K) or `/dev/cs1237_device` (12K) gauge tap, fork/vfork safety, build switches |
| `sglog.c` | per-print CSV logger, app-log follower (print phases, sessions, alerts) |
| `sgweb.c` | `live.json` feed (every 0.5 s), command intake from `sgwebd`, tare / auto-tare / k |
| `sgheat.c` | vat resin heating (16K only, `SG_HAS_HEATER=1`), Z-axis resin mixing (16K & 12K), Z axis access |
| `sgwait.c` | dynamic wait, wait & heat, tare in the wait, settings snapshot, the 20 Hz wait thread |
| `sgexpo.c` | exposure time override per layer class (also armed before a job) |
| `sgtilt.c`, `sgdl.c`, `sgpeel.c` | unified Tilt Control: custom tilt speeds (Normal + Fast mode via `T_PROFPTR`), two-stage fix, Dynamic Lift (`sgdl.c`), Dynamic Tilt (`sgpeel.c`: 3-mode Geometry Gate + force stability + `VMAX=0` braking), slow layers, X move (`sgdl.c` and `sgpeel.c` are pure C, host-tested) |
| `sglayer.c` | SPI RLE layer stream tap producing live layer preview and print geometry (`cm2`, `ymin`, `ymax`, `zones`) for Dynamic Tilt |
| `sgfan.c` | Smart UV Fan PWM controller (25 kHz ultrasonic, OFF by default) |
| `sgzmon.c` | Z monitor: print height per layer from the Z step counter and the app's Z targets; `LEVELS.csv` (Z zero found by each job's levelling) |
| `sgmach.c` | machine settings file (live struct + app saver), Flex Plate set |
| `sgsys.c` | CPU / RAM / storage meters |
| `sgspi.c`, `sgdisp.c`, `sgmx.c`, `sgmxmask.h` | display-board link (SPI tap), LCD image / fan / UV control (Rev A SoC + Rev B FPGA `SG_DSP_PWM_GET`), **Multi Exposure** (masking the layer stream per quadrant for 16K & 12K). `sgnoaa.c` holds stand-ins when built without `-DSGTAP_AA` |

### How a patch is made safe
1. A `*_sig[]` table lists code words at fixed addresses (for example `{0x7d17c, 0xeb01570b}`); the module
   switches itself off unless every word matches the running binary.
2. Values are written with aligned word/float stores into the app's own structures; the app's own next pass
   uses them (nothing is blocked, no app lock is taken, a wait can only get shorter).
3. Every module has a kill-switch file (below) and a safe default (a failed check = do nothing).

### Key structures (V1.5.9 baseline — see `sgaddr.h` for 16K Rev B and 12K Rev A/B)
* Print struct `P = *(uint32_t *)0x2eb6d8` (heap; **stays after a job** until the finished screen is dismissed):
  `+0x2ac` layer (0-based), `+0x30b` state (2 = wait after retract), `+0x30c` exposing flag, `+0x318` wait start
  (ms, CLOCK_MONOTONIC_RAW), `+0x338` exposure start, `+0x24c` exposure time (float ms), `+0x248` UV PWM (float),
  `+0x25c` wait after retract (float ms), `+0x220` / `+0x228` target Z and thickness of the current layer
  (float mm), `+0x110` / `+0x114` bottom / transition layer counts, `+0x37c` skip mask (bit 4 = level).
* Machine settings struct at `0x39fa30` (floats / doubles; Z zero at `+0x40`, I204 / I205 resin and levelling
  values), tilt profile at `0x39fb40`. Z axis struct `*(0x2fa124)`: `+0x18` mm/step, `+0x38` zero copy
  (refreshed only at a restart), `+0x50` position in steps; tilt axis `*(0x2fa124 + 4)`.
* Printer state word `0x30280c` (10 = printing; stays 10 until the print is acknowledged on the screen).

## Dashboard and helper
* `mods/customer/mod/www/index.html` is served by the app's web server. It polls `/tmp/sgweb/live.json`, talks
  SDCP v3 over the websocket on :3030 (status, print control, upload) and posts commands to `sgwebd` on :8080.
* `sgwebd.tcl` (Jim Tcl) validates commands against a whitelist, keeps login sessions in memory (token header
  `X-SG-Token`, password = the root password), writes settings files and hands the commands to the library.
  `machlib.tcl` / `machguard.tcl` read, write and guard `machine_param_ref.bin` (22/23-byte header + JSON + CRC).
* Opt-in features (`sgwebd` `/api/optin`, stored in `sglog/optin.txt`): anything that may not be fully revertable or that
  opens the printer wider stays locked until the owner switches it on in the Developer card (printer password + a list
  of what it means). Now: `gaugefw` (16K strain gauge board firmware installer, `/api/gaugefw`, images made at build
  time by `tools/build_mod.sh` + `tools/gauge_fw.py` into `mod/gaugefw/`, original kept in `sglog/gaugefw_backup/`) and
  `terminal` (`/api/term`: one shell command at a time as root, no input, 10 min limit, every command appended to
  `sglog/terminal.log`). A new one: `optin_feats` in `sgwebd.tcl`, a row in the Developer card, `OI_TXT` in the page.
* `GET /api/diag?t=camera|network|system|gauge|logs|all` (login): fixed read-only shell snippets + TCP probes of
  sgcam (:8091) and the app's RTSP server (:554); the page's Diagnostics card adds findings from the report.
* Machine settings card: `MALL` in the page maps every `M5000` line of Elegoo's machine .gcode to the app's JSON key
  (`ax0.`/`ax1.` = `axis_params[0/1]`, `rp.` = `rotate_param`, `[i]` = array element; keys from the app's strings,
  the axis/rotate layout is not checked on a printer yet: a key not found shows "–"). Only `MSET` / `MTILT` rows write.
* Print report (Job history card, chart button): built in the browser from the job CSV (pull = −g_min per layer).
* `stock_restore.sh` reads `/customer/mod/TARGET` (emitted by `tools/targets.py`), verifies the target-specific
  cached stock image, and arms U-Boot's own recovery (`EMMCUpgradeEnable`).

## Settings and data files (`/media/mmcblk0p2/sglog/`)
See the table at the end of `docs/user_manual.html` (WAIT, SETTINGS, profiles/, K, TILTCUSTOM, DYNLIFT, GSYNC,
MULTIEXPO, layertilt/, UISLEEP, machine_backups/, LEVELS.csv, the job CSVs ...). Live backups of replaced files go
to `live_backup_<date>/` by convention.

## Kill switches
`touch /customer/mod/<name>` then restart / power-cycle: `sgtap_disable` (whole library), `sgwebd_disable`,
`sgcam_disable`, `sgheat_disable`, `sgwait_disable`, `sgexpo_disable`, `sgzmon_disable`, `sgmx_disable`,
`sgtilt_disable`, `sgmach_disable`, `machguard_disable`, `sguisleep_disable`, `sgui_disable` (web OK / light / sound), `sgpick_disable` (touch-screen resin profile picker), `sggauge_disable` (gauge poll pacing). Job logging off:
`touch /media/mmcblk0p2/sglog/DISABLE`.

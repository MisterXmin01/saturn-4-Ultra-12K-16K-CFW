# Project Plan (`saturn-4-Ultra-12K-16K-CFW`)

Single high-level architecture and roadmap reference for the Saturn 4 Ultra 12K/16K custom firmware.
Session-to-session progress, active work, and next steps are tracked exclusively in [`STATUS.md`](../STATUS.md).

---

## 1. Safety & Platform Invariants

- **Customer-volume-only CFW:** Only the `customer` UBI volume may be modified. Never modify CIS, IPL, IPL_CUST, U-Boot, partition layout, kernel, or `rootfs`. No `fw_setenv` outside `mods/customer/mod/stock_restore.sh`.
- **No cross-flashing:** Never flash an image built for one board/firmware revision onto another.
- **Native C (`mods/src/sgtap/`):** Cross-compile with `arm-linux-gnueabihf-gcc` against target glibc 2.28 (32-bit `time_t`/`off_t`, zero warnings, `fork`-safe, no `strtol`/`strtoull`/`atoi`/`sscanf`/`scanf`).
- **Runtime safety:** Every memory-patching module validates fixed `*_sig[]` machine-code words at startup (disabling itself on mismatch) and honors `/customer/mod/<module>_disable` kill switches.
- **Live printer actions:** Require explicit user approval; replacing `libsgtap.so` requires a full power cycle.

---

## 2. Multi-Target Firmware Architecture (Complete — 4/4 Targets)

The build system (`tools/targets.py` → `tools/build_mod.sh`) strictly verifies 5 identity fields (`chitu` SHA-256, stock image MD5, stock image size, `cbd_board_name`, and `#upgrade_bin_version`) and fails loudly on any mismatch:

| Target | Stock FW | Board ID | LCD | Vat Heater | UV PWM |
|---|---|---|---|---|---|
| `s4u16k_revA` | `V1.5.9` | `zhinengpai-3dbs009` | `15120×6230` | Yes (`HAS_HEATER=1`) | SoC `pwm0` (`hw_id=0`) |
| `s4u16k_revB` | `V1.5.7B` | `zhinengpai-3dbs009s` | `15120×6230` | Yes (`HAS_HEATER=1`) | FPGA PWM0 (`hw_id=4`, `SG_DSP_PWM_GET`) |
| `s4u12k_revA` | `V1.5.3` | `zhinengpai-3ds006` | `11520×5120` | No (`HAS_HEATER=0`) | SoC `pwm0` (`hw_id=0`) |
| `s4u12k_revB` | `V1.5.4B` | `zhinengpai-3ds006s` | `11520×5120` | No (`HAS_HEATER=0`) | FPGA PWM0 (`hw_id=4`, `SG_DSP_PWM_GET`) |

- **Verification:** `python3 tools/analysis/check_addrs.py` validates 100% of signature words and ramp instructions across all four `chitu` binaries (906/906 words).
- **CPU busy-loop patch (`tools/patch_cpu.py`):** Supports all 4 stock `chitu` SHA-256 hashes (UI sleep, camera scan, UDP poll, low-resin resume).
- **UV PWM monitoring:** Rev B targets (`hw_id=4`) read live UV duty via `chitu`'s internal PWM getter (`SG_DSP_PWM_GET`) instead of SoC sysfs.

---

## 3. Unified Tilt Control Architecture

Tilt Control is layered so pure decision math stays host-testable (`-Wall -Wextra -Werror`, zero `libm`, zero `chitu` pointers) and decoupled from hardware SPI execution:

```text
sglayer.c (SPI RLE tap -> preview + cm2, ymin, ymax, zones)
    │
    ▼
sgpeel.c  (Pure C: Geometry Gate + Force Stability + vfast gating)  ◄── sgpeeltest.c
    │
    ▼
sgdl.c    (Pure C: adaptive release start speed per layer)          ◄── sgdltest.c
    │
    ▼
sgtilt.c  (Hardware: fq6630/TMC5130 SPI, VMAX=0 braking, cur_steps sync, SP_FILE, live.json)
    │
    ▼
sgwebd.tcl ◄──► index.html #tiltcard (Validated API + 3-tab UI)
```

### Subsystems & Precedence
`Kill switch > Slow Layers > Base Layers floor > Geometry Gate (mode-aware) > Force Stability / Dynamic Lift`

1. **Tilt Speed (`tc_*`/`tp_*`):** 1-stage or 2-stage release (`0° → 140°`) and return (`140° → 0°`) speeds (`10–144 °/s`), split at layer `N`.
2. **Slow Layers (`sl_*`):** Per-job layer ranges that enforce a slow profile and suspend active Dynamic Lift / Dynamic Tilt shortening.
3. **Dynamic Lift (`sgdl.c`):** Adapts stage-1 release start speed from peak peel force and accelerates to stage-2 speed (`vfast`) after separation.
4. **Dynamic Tilt (`sgpeel.c` + `sglayer.c`):** Shortens release stroke (`< 140°`) via smooth `fq6630` ramp braking (`VMAX = 0`) and syncs `axis->cur_steps` for a symmetric return.

### Geometry Gate & Force Detector (Released in `v1.11`)
- **3-mode `vis_mode`:** `0` = Off (`gate = min_deg`, `vfast_gate = 0`), `1` = Multi-part only (active when `!gm->valid || zones >= 2`), `2` = Always (active on all lit layers).
- **Calibrated `sp_geom_angle(gm, geom_pct)`:** `lever = 1.0 - 0.68 * ymax`, `d_part = (0.08 + 0.18 * clamp(sqrt(cm2 / 60.0), 0, 1)) * (geom_pct / 100.0)` with tunable `geom_pct` (`50–150%`, default `100%`) and no redundant `+ 0.5 * win_deg` padding.
- **Force stability:** Sliding-window least-squares slope + peak-to-peak band + active-pull rebound guard (40% rebound from `< -60 g` peak), supporting both 12K 40 Hz CS1237 and 16K 5 Hz UART gauges.
- **Backward compatibility:** `sp_load()` and `sgwebd.tcl` `peel set` accept both legacy 8-field and 9-field configs (`vis_mode` `0..2`, `geom_pct` `50..150`).

---

## 4. Open Roadmap Items

1. **Dynamic Tilt Telemetry & Live Verification:**
   - Optional per-layer stop-reason codes (`shortened`, `gate`, `base`, `full`, `slow`, `obs`) in `#sphist` and optional CSV columns (`sp_geom`, `sp_gate`, `sp_stop`, `sp_cm2`, `sp_ymax`, `sp_zones`) for offline tuning.
   - Live print verification on 12K Rev B (`V1.5.4B`) covering single-object center prints and multi-part front+rear plates, plus ongoing angle/stroke tuning.
2. **12K Dashboard Cleanup (`HAS_HEATER=0`):**
   - Hide or disable unused vat heater / Wait & Heat UI cards on 12K targets where no built-in vat heater exists.

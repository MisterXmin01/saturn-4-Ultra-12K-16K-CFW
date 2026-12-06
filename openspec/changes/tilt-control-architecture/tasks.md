# Tasks: Unified Tilt Control Architecture & Tunable Geometry Gate

## Phase 1 — Geometry Gate Redesign & Unit Tests (Pure C, Host-Testable)

- [x] **1.1 Update `sp_cfg` and `sp_geom_angle()` in `mods/src/sgtap/sgpeel.c`**
  - Replace `use_vision` (`0|1`) with `vis_mode` (`0 = off`, `1 = multi-part (zones >= 2)`, `2 = always`) and add `geom_pct` (`50..150`, default `100`) in `struct sp_cfg`, `sp_cfg_defaults()`, and `sp_cfg_clamp()`.
  - Recalibrate `sp_geom_angle()` (`lever = 1.0 - 0.68 * ymax`, `d_part = (0.08 + 0.18 * sqrt(cm2 / 60.0)) * geom_pct / 100.0`).
  - Remove the redundant `+ 0.5 * cfg->win_deg` padding in `sp_det_start()`; apply geometry gate to `gate_deg` and `vfast_gate` only when `vis_mode == 2 || (vis_mode == 1 && (!gm || !gm->valid || gm->zones >= 2))`.
- [x] **1.2 Fix and expand host unit tests in `mods/src/sgtap/sgpeeltest.c`**
  - Fix existing tests broken by `use_vision = 0` default.
  - Add tests for: single centered object (`ymax=0.55, cm2=2.4, zones=1`) in `vis_mode = 0, 1, 2`; `geom_pct` scaling (`75%`, `100%`, `130%`); multi-part hinge protection (`zones = 2, ymax = 0.90`); invalid layer image fallback; base layer floor; suction plateau; 16K 5 Hz sparse sampling.
  - Verify `gcc -Wall -Wextra -Werror mods/src/sgtap/sgpeeltest.c -o /tmp/sgpeeltest && /tmp/sgpeeltest` and `sgdltest.c` pass with zero warnings.

## Phase 2 — Runtime Integration, Persistence & `sgwebd.tcl` API

- [x] **2.1 Update `sgtilt.c` persistence, command handler, and `live.json` telemetry**
  - Update `sp_load()` to accept both legacy 8-field and new 9-field `SP_FILE` formats; update `sp_save()`, `sgtilt_peel_cmd()`, `sgtilt_peel_get()`, and `sgtilt_peel_json()` (`"vis":0|1|2`, `"gpct":50..150`).
  - Ensure `sp_owns_vfast()` and `sp_poll()` respect `vis_mode` cleanly so Dynamic Lift `vfast` handoff is never blocked unnecessarily on single-zone layers when `vis_mode == 1`.
  - Cross-compile `libsgtap.so` for 12K Rev B (`WORK=work/s4u12k_v154B`) and verify zero warnings and glibc 2.28 symbol check.
- [x] **2.2 Update `mods/customer/mod/sgwebd.tcl` validation**
  - Extend `peel set` regex and range checks to accept 8 or 9 parameters (`vis_mode` in `0..2`, optional `geom_pct` in `50..150`).

## Phase 3 — Dashboard UI (`mods/customer/mod/www/index.html`)

- [x] **3.1 Upgrade Dynamic Tilt tab (`#spcard`) controls & status**
  - Replace binary `#spvis` checkbox with a 3-mode Geometry Gate control (`Off` / `Multi-part` / `Always`) and add `Geometry scale (50–150%)` input.
  - Update JS state sync (`SPv`, `peel set` command builder, quick-toggle in feature bar, `#spsub` summary, `#sphist` table) and help text (`qnote`) to document the 3 modes and precedence.
  - Remove `(Proof of Concept)` tag once ready, and verify zero duplicate HTML element IDs in `index.html`.
- [x] **3.2 Clarify cross-tab Tilt Control indicators (`#tiltcard` / `#dlcard`)**
  - Reflect active Geometry Gate mode in `#dlcard` help/status when Dynamic Lift is enabled.

## Phase 4 — Telemetry & Iterative Tuning Tools (Optional / Follow-up)

- [ ] **4.1 Add per-layer stop-reason and optional CSV logging (`sgtilt.c`, `sglog.c`, `sgcolumns.h`)**
  - Record stop/hold reason per layer (`shortened`, `gate`, `base`, `full`, `slow`, `obs`) in `sp_hist` and display it concisely in `#sphist`.
  - Decide whether to append Dynamic Tilt columns (`sp_geom`, `sp_gate`, `sp_stop`, `sp_cm2`, `sp_ymax`, `sp_zones`) to per-print CSV logs for offline analysis.
- [ ] **4.2 Live printer verification (requires explicit user approval)**
  - Deploy updated `libsgtap.so` (with backup + full power cycle), `sgwebd.tcl`, and `index.html` to 12K Rev B (`V1.5.4B`) and verify on both a single-object center print and a multi-part front+rear print.

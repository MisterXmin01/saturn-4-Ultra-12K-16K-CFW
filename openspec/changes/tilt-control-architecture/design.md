# Design: Unified Tilt Control Architecture & Tunable Geometry Gate

## Architecture Overview

Tilt Control is split cleanly into four layers so tuning one heuristic never entangles hardware register access or UI plumbing:

```
  [sglayer.c]  (SPI RLE tap -> 320x180 preview + cm2, ymin, ymax, zones)
       │
       ▼
  [sgpeel.c]   (Pure C, zero libm, host-tested: Geometry Gate + Force Stability + vfast approval)
       │         ▲
       │         │ (shared release gauge stream + base_raw + k)
       ▼         │
  [sgdl.c]     (Pure C, host-tested: adaptive start_ds controller per layer)
       │
       ▼
  [sgtilt.c]   (Hardware execution: fq6630/TMC5130 SPI, VMAX=0 braking, cur_steps sync, persistence, live.json)
       │
       ▼
  [sgwebd.tcl] ◄──► [index.html #tiltcard]  (Validated write API + 3-tab UI + live telemetry)
```

## Key Design Decisions

### 1. Why the Current Geometry Gate Overshot (`50° → 65° → 70°`)

On the observed print (`L273–L275`, single centered object: `cm2 = 2.4`, `ymax = 0.55`, `zones = 1`, `min_deg = 50`, `win_deg = 6`):
1. `sp_geom_angle()` used `d_part = 0.14 + 0.18 * sqrt(cm2 / 50.0)` and `lever = 1.0 - 0.72 * ymax`:
   - `lever = 0.604`, `d_part = 0.1794`, `d_need = 0.297` → `geom_deg = 61.6°`.
   - Even a tiny 0.5 cm² support at `ymax = 0.55` got `d_part = 0.158` → `58°`.
2. `sp_det_start()` added `vgate = gdeg + 0.5 * cfg->win_deg` (`61.6° + 3° = 64.6°` → `65°`), double-counting follow-through margin that `sp_det_feed()` already enforces via the sliding window + hardware braking ramp (`~2°–5°`).
3. `use_vision` was binary (`0/1`) and applied the full hinge-protection floor even when `zones == 1`, where there is no front-part/rear-part quiet gap to guard against.

### 2. Redesigned Geometry Gate (`vis_mode` + `geom_pct` + Calibrated Formula)

1. **Three-mode `vis_mode` (replaces boolean `use_vision`):**
   - `0` = **Off**: no geometry gate (`gate = min_deg`, `vfast_gate = 0`).
   - `1` = **Multi-part only** *(recommended when enabled)*: gate activates when `!gm->valid || gm->zones >= 2`. On `zones == 1`, `gate = min_deg` and `vfast_gate = 0`, letting the strain gauge stop/accelerate cleanly as soon as the single object separates.
   - `2` = **Always**: gate activates on every lit layer (`zones >= 1`), useful for very flexible/low-force resins or users who want an explicit rear-hinge floor even on single parts.
2. **Recalibrated `sp_geom_angle(gm, geom_pct)`:**
   - Reduce the uncalibrated constant floor so small/medium parts aren't penalized while large/rear-hinge parts stay protected:
     - `lever = 1.0 - 0.68 * ymax` (1.00 at front edge → 0.32 at rear hinge)
     - `area_f = clamp(sqrt(cm2 / 60.0), 0.0, 1.0)`
     - `d_part = (0.08 + 0.18 * area_f) * (geom_pct / 100.0)`
     - `d_need = d_part / lever`
     - `c = 1.0 - SP_CRANK_140 * d_need` → `sp_acos_deg(c)` (clamped to `128°` if `d_need >= 0.96`).
   - Example values at `geom_pct = 100%`:
     - `cm2 = 2.4, ymax = 0.55` (user's test print): `lever = 0.626`, `d_part = 0.116`, `d_need = 0.185` → **`Geom ≈ 47.7°`** (vs `62°` before! Below `min_deg = 50°`, so zero unnecessary penalty even in `Always` mode).
     - `cm2 = 6.0, ymax = 0.90` (multi-part rear hinge test): `lever = 0.388`, `d_part = 0.137`, `d_need = 0.353` → **`Geom ≈ 67.9°`**, and at `cm2 = 20.0, ymax = 0.90`: `d_part = 0.184`, `d_need = 0.474` → **`Geom ≈ 80.6°`** (still blocks premature front-part stops at 25°–60°!).
     - `geom_pct` tunable from `50%` (aggressive/shorter) to `150%` (conservative/deeper), step `5%`, default `100%`.
3. **Remove redundant `+ 0.5 * win_deg` from `sp_det_start()`:**
   - `vgate = gdeg` directly (since `sp_det_feed()` already requires a stable trailing window and hardware deceleration adds 2°–5°).
   - `gate = max(min_deg, vgate)` when gate is active for the current layer; `gate = max(gate, base_deg)` when `layer1 <= base_layers`.

### 3. Config Struct, File Format & `sgwebd.tcl` Command Compatibility

In `struct sp_cfg`:
- Rename/repurpose `int use_vision` → `int vis_mode` (`0 = off, 1 = multi-part, 2 = always`).
- Add `int geom_pct` (`50..150`, default `100`).

Persistence (`SP_FILE` in `sg_csvdir`):
- Format: `%d %d %d %d %.1f %.1f %.1f %d %d\n` (`on min base bl win grad band vis_mode geom_pct`).
- Backward compatibility in `sp_load()`: accept `n == 8` (legacy: `geom_pct = 100`, `vis_mode = clamp(v[7], 0, 2)`) or `n == 9`.
- `sgwebd.tcl` `peel set`: accept both 8-argument (legacy) and 9-argument forms, validating `vis_mode` in `0..2` and `geom_pct` in `50..150`.
- `live.json` `"peel"` object: keep `"vis": <0|1|2>` and add `"gpct": <50..150>` so existing consumers do not break.

### 4. Unified Tilt Control Precedence & UI Organization

Maintain the 3-tab `#tiltcard` layout (`Tilt Speed`, `Dynamic Lift`, `Dynamic Tilt`) with clearer cross-tab visibility:
- **Precedence rule** (documented in UI help & enforced in `sgtilt.c`):
  `Kill switch > Slow Layers > Base Layers floor > Geometry Gate (mode-aware) > Force Stability / Dynamic Lift`.
- **Dynamic Tilt tab (`#spcard`):**
  - Remove `(Proof of Concept)` label once Phase 1–2 are verified on printer.
  - Replace binary geometry gate toggle with a compact 3-way selector (`Off` / `Multi-part` / `Always`) + `Geometry scale (50–150%)` input (hidden/dimmed when mode is `Off`).
  - Keep the live per-layer table (`Layer Area HingeY Zones Geom° Gate° Stop°`) and add a compact reason tag or summary badge so the user immediately sees *why* a layer stopped where it did.
- **Dynamic Lift tab (`#dlcard`):**
  - Clarify in status line whether `vfast` is currently gated by Geometry Gate (`vis_mode`) or force-only.

### 5. Iterative Tuning & Verification Strategy

Because the user plans to refine Tilt Control over time:
- Keep **all** decision math inside pure-C, host-testable headers (`sgpeel.c`, `sgdl.c`) with zero `chitu` memory pointers and zero `libm` calls.
- Any formula tweak starts by updating/adding a scenario in `sgpeeltest.c` / `sgdltest.c`, running host tests (`gcc -Wall -Wextra -Werror`), then cross-compiling `libsgtap.so` for the target.
- Keep Phase 4 (CSV logging of `sp_geom`, `sp_gate`, `sp_stop`, `sp_cm2`, `sp_ymax`, `sp_zones`) optional/cleanly scoped so it can be toggled or added without bloating `live.json`.

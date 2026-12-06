# Capability: Tilt Control (`tilt-control`)

## ADDED Requirements

### Requirement: Four-Subsystem Tilt Control Architecture
Tilt Control SHALL be organized into four cooperating subsystems with clear precedence and non-overlapping responsibilities:
1. **Tilt Speed** (`tc_*` / `tp_*`): defines baseline 1-stage or 2-stage release (`0° → 140°`) and return (`140° → 0°`) angular speeds (`10–144 °/s`) and stage angles (`0` or `10–120°`), split at layer `N`.
2. **Slow Layers** (`sl_*`): per-job layer ranges that override Tilt Speed with a conservative slow profile and suspend both Dynamic Lift and Dynamic Tilt on those layers.
3. **Dynamic Lift** (`sgdl.c` + `dl_*`): adaptively controls release stage-1 start speed (`10 °/s` up to configured stage-1 speed) based on per-layer peak peel force, and accelerates to stage-2 speed (`vfast`) upon separation detection.
4. **Dynamic Tilt** (`sgpeel.c` + `sglayer.c` + `sp_*`): actively shortens the release stroke (`< 140°`) via smooth `fq6630` ramp braking (`VMAX = 0`) once separation is confirmed by force stability and safety gates, updating `chitu`'s `axis->cur_steps` for a symmetric return stroke.

#### Scenario: Slow Layers override Dynamic Lift and Dynamic Tilt
- **WHEN** the current layer belongs to an active Slow Layers range (`sl.active == 1`)
- **THEN** Tilt Control SHALL execute the Slow Layers speed profile
- **AND** Dynamic Lift speed adaptation and Dynamic Tilt active stroke shortening SHALL be bypassed for that layer (Dynamic Tilt may still observe/log).

#### Scenario: Kill switches disable subsystems safely
- **WHEN** `/customer/mod/sgtilt_disable`, `/customer/mod/sgpeel_disable`, or `/customer/mod/sglayer_disable` exists
- **THEN** the corresponding subsystem SHALL remain inactive without affecting stock `chitu` tilt execution or other enabled subsystems.

---

### Requirement: Configurable Layer Image Geometry Gate Modes
Dynamic Tilt and Dynamic Lift SHALL support a three-mode Layer Image Geometry Gate (`vis_mode`) instead of a single binary toggle:
- `0` (**Off**): Geometry gate is disabled; `gate_deg` uses only `min_deg` (and `base_deg` for base layers), and `vfast_gate = 0`.
- `1` (**Multi-part only**): Geometry gate applies ONLY when `sglayer.c` detects multiple front-to-back object zones (`zones >= 2`) or when layer image data is unavailable (`!gm->valid`). On single-zone layers (`zones == 1`), force-stability and peak-recovery operate without inflating `gate_deg` above `min_deg`.
- `2` (**Always**): Geometry gate applies on all lit layers (`zones >= 1`), using the calibrated geometry angle and user-configured geometry scale/margin.

#### Scenario: Single centered object in Multi-part only mode
- **WHEN** `vis_mode == 1` (Multi-part only), `min_deg == 50`, and a single object is centered at `ymax = 0.55`, `cm2 = 2.4`, `zones = 1`
- **THEN** `gate_deg` SHALL remain at `min_deg` (`50°`) instead of being inflated to `64°–65°`
- **AND** Dynamic Tilt SHALL stop as soon as force stability is confirmed after `50°`.

#### Scenario: Multi-part plate with front and rear objects
- **WHEN** `vis_mode` is `1` (Multi-part only) or `2` (Always) and `sglayer.c` reports `zones >= 2` with a rear part at `ymax = 0.90`
- **THEN** `gate_deg` and `vfast_gate` SHALL enforce at least the calibrated geometry angle for the rear part
- **AND** neither Dynamic Lift `vfast` speedup nor Dynamic Tilt early stop SHALL trigger during the quiet force gap between the front part peel and the rear part peel.

#### Scenario: Missing or invalid layer image
- **WHEN** `vis_mode` is `1` or `2` and `sglayer.c` has no valid layer image (`!gm->valid`)
- **THEN** `sp_geom_angle()` SHALL return a conservative fallback angle (`>= 120°`) so neither multi-part speedup nor early stop can fail unsafe.

---

### Requirement: Calibrated and Tunable Geometry Gate Model
The geometry gate calculation (`sp_geom_angle()`) SHALL be calibrated so it does not over-penalize small or mid-plate cross-sections, and SHALL expose a tunable geometry scaling/margin parameter (`geom_scale` or `geom_pct`, e.g. `50%–150%`, default `100%`) so the user can adjust gate conservatism from the dashboard.
Furthermore, `sp_det_start()` SHALL NOT unconditionally add `+ 0.5 * win_deg` on top of `geom_deg`, because `sp_det_feed()` already enforces the sliding stability window and hardware ramp braking adds physical follow-through travel.

#### Scenario: Small single object in Always mode
- **WHEN** `vis_mode == 2` (Always), `geom_pct == 100`, `min_deg == 50`, and a small object sits at `ymax = 0.55`, `cm2 = 2.4`
- **THEN** `gate_deg` SHALL equal `max(min_deg, geom_deg)` without an extra `+ 0.5 * win_deg` inflation
- **AND** adjusting `geom_pct` below `100%` (e.g. `75%`) SHALL proportionally reduce the computed `geom_deg` clearance requirement while respecting `min_deg`.

#### Scenario: Base layers always honor base angle floor
- **WHEN** 1-based layer number `<= cfg->base_layers`
- **THEN** `gate_deg` SHALL be at least `cfg->base_deg` regardless of `vis_mode`, `geom_pct`, or `min_deg`.

---

### Requirement: Force-Stability Early-Stop Detector & Multi-Target Sampling
Dynamic Tilt's sliding-window force-stability detector SHALL work reliably on both 12K (`CS1237` 40 Hz) and 16K (`UART` 5 Hz) strain gauges:
- Evaluate least-squares slope (`|slope * span| <= grad_g`) and peak-to-peak spread (`band <= band_g`) over the sliding window `win_deg`, with sparse-sample window extension up to `SP_MIN_PTS` on 5 Hz gauges.
- Enforce the active-pull rebound guard (block triggering while mean force has not rebounded at least 40% from a deep negative peel peak `< -60 g`).
- Record a machine-readable stop/hold reason per layer (`shortened`, `gate_limited`, `base_layer`, `full_stroke`, `observe_only`, `slow_layer`) for UI and log diagnostics.

#### Scenario: Wide suction plateau is blocked
- **WHEN** force remains pinned near a deep peel peak (`-300 g`) across `40°–90°`
- **THEN** the active-pull rebound guard SHALL prevent early stop until the force rebounds and stabilizes after separation.

#### Scenario: 16K 5 Hz sparse sampling
- **WHEN** gauge samples arrive every `~14°` (5 Hz at 72 °/s)
- **THEN** the detector SHALL collect at least `SP_MIN_PTS` samples and trigger cleanly after separation without requiring 40 Hz sample density.

---

### Requirement: Backward-Compatible Persistence, API, and Dashboard Controls
Configuration persistence (`SP_FILE`), the `sgwebd.tcl` `peel set` command, and `live.json` telemetry SHALL remain backward-compatible with existing saved configs:
- `sp_load()` SHALL accept both legacy 8-field `SP_FILE` files (mapping legacy `vis = 1` to `vis_mode = 1` or `2` as defined in design) and extended files with `geom_pct`.
- `sgwebd.tcl` SHALL validate all new parameter ranges strictly before forwarding to `libsgtap.so`.
- The `tiltcard` Dashboard UI SHALL provide clear controls for all tunable Tilt Control parameters, show live active-state badges across all 3 tabs, and contain zero duplicate HTML element IDs.

#### Scenario: Upgrading from existing v1.10 config file
- **WHEN** `libsgtap.so` boots with an existing 8-field `SP_FILE` from `V1.10`
- **THEN** `sp_load()` SHALL parse all 8 existing fields without error and populate new tuning parameters with their safe defaults.

---

### Requirement: Host Unit Test Coverage for Pure Tilt Logic
`mods/src/sgtap/sgpeeltest.c` and `mods/src/sgtap/sgdltest.c` SHALL compile cleanly on host GCC with `-Wall -Wextra -Werror` and pass all assertions, covering:
- Single-part center object (`vis_mode` 0, 1, 2)
- Multi-part front + rear hinge protection (`zones >= 2`)
- Adjustable `geom_pct` scaling
- Suction plateau blocking
- Base layer floor
- 16K 5 Hz sparse sampling
- Dynamic Lift `vfast` handoff gating

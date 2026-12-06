# Proposal: Unified Tilt Control Architecture & Tunable Geometry Gate

## Why

The current Tilt Control stack (`Tilt Speed`, `Slow Layers`, `Dynamic Lift`, and `Dynamic Tilt` PoC) works well in production on 12K Rev B (`V1.5.4B`), but it grew incrementally and now shows two structural limitations:

1. **Overly aggressive Layer Image Geometry Gate in Dynamic Tilt:**
   Observed on live prints (e.g., single object centered at `HingeY 55%`, `Zones 1`, `Area 1.9–2.4 cm²`):
   - With Geometry Gate OFF, the force-stability detector cleanly stopped at `51°–55°` (`Gate 50°`).
   - With Geometry Gate ON, `sp_geom_angle()` produced `Geom 61°–62°`, `sp_det_start()` added `+ 0.5 * win_deg` (`+3°` → `Gate 64°–65°`), and follow-through + braking pushed the actual stop to `68°–70°` — wasting ~15°–18° of stroke on a single centered object that had already separated.
   - Root causes in `mods/src/sgtap/sgpeel.c`:
     - Hardcoded, uncalibrated clearance floor (`d_part = 0.14 + 0.18 * sqrt(cm2 / 50.0)`) and lever model (`1.0 - 0.72 * ymax`).
     - Extra `+ 0.5 * win_deg` padding added unconditionally on top of `geom_deg`, even though `sp_det_feed()` already requires a trailing stability window and hardware ramp braking adds another ~2°–5°.
     - Binary `use_vision` toggle (`0` or `1`) treats single-zone prints (`zones == 1`) identically to multi-zone plates (`zones >= 2`), even though the primary safety role of the gate is multi-part hinge protection (preventing early stop/speedup in the quiet gap between a front part and a rear hinge-side part).
2. **Need for a clean, modular Tilt Control specification for ongoing tuning:**
   Tilt Control spans 4 tightly coupled subsystems (`sgtilt.c`, `sgdl.c`, `sgpeel.c`, `sglayer.c`) plus `sgwebd.tcl` and the 3-tab `tiltcard` UI. Without a living OpenSpec specification and clear parameter/API boundaries, future tweaks risk regressions in unit tests (e.g., `sgpeeltest.c` already drifted when `use_vision` default changed to `0`), config persistence, or interactions between Dynamic Lift, Dynamic Tilt, and Slow Layers.

## What Changes

Establish a cohesive, spec-driven **Tilt Control** architecture covering all 4 subsystems and deliver phased, independently tunable improvements:

- **Phase 1 — Geometry Gate Redesign & Calibration (`sgpeel.c`, `sglayer.c`):**
  - Replace binary `use_vision` with a 3-mode Geometry Gate (`0 = Off`, `1 = Multi-part only (zones >= 2)`, `2 = Always`) — defaulting safely while eliminating unnecessary stroke penalty on single-object prints.
  - Recalibrate `sp_geom_angle()` with a less conservative clearance curve and remove the redundant `+ 0.5 * win_deg` gate inflation.
  - Add a user-tunable **Geometry Gate Aggressiveness / Margin** parameter (e.g., scale/offset or clearance factor) so the user can fine-tune hinge protection from the dashboard without recompiling.
  - Fix and expand `sgpeeltest.c` host unit tests to cover single-part center, single-part rear hinge, multi-part front+rear, suction plateau, base layers, and 16K 5 Hz sparse sampling.
- **Phase 2 — Config Persistence, `sgwebd.tcl` API & Dashboard UI (`sgtilt.c`, `sgwebd.tcl`, `index.html`):**
  - Extend `peel set` command and `SP_FILE` persistence in a backward-compatible way (old 8-field files load cleanly with defaults for new fields).
  - Upgrade the Dynamic Tilt tab (graduate from PoC): Geometry Gate mode selector + tunable margin/gain control, clearer telemetry breakdown (`Geom°`, `Gate°`, `Stop°`, `Reason`), and explicit interaction indicators with Dynamic Lift and Slow Layers.
- **Phase 3 — Unified Separation Detector & Lift/Tilt Handoff (`sgpeel.c`, `sgdl.c`, `sgtilt.c`):**
  - Clarify and unify the contract between Dynamic Lift (`vfast` speedup) and Dynamic Tilt (early stop), ensuring `vfast_gate` respects the new Geometry Gate mode and never conflicts with braking or Slow Layers.
  - Ensure `dl_cfg` and `sp_cfg` expose clean, non-overlapping responsibilities and live status summaries in `tiltcard`.
- **Phase 4 — Telemetry & Diagnostics (`sglog.c`, `sgcolumns.h`, `sgtilt.c`):**
  - Expose Dynamic Tilt per-layer metrics (or dedicated CSV/log fields) and stop-reason codes (`force`, `gate`, `base`, `full`, `slow`) so real print data can drive future tuning iterations.

## Target Scope & Constraints

- **In scope (shared across all 4 targets):** `s4u12k_revB` (`V1.5.4B`, primary test printer), `s4u12k_revA` (`V1.5.3`), `s4u16k_revA` (`V1.5.9`), `s4u16k_revB` (`V1.5.7B`). Must preserve 12K 40 Hz CS1237 vs 16K 5 Hz UART sampling tolerances and target-specific `LP_MM_W`/`LP_MM_H` dimensions in `sglayer.c`.
- **Out of scope:** Hardware-level `fq6630` (`TMC5130`) SPI protocol changes, Z-axis (`sgwait.c` / `sgzmon.c`), vat heater (`sgheat.c`), and 12K dashboard heater cleanup (tracked separately).
- **Customer UBIFS impact:** Negligible (~2–4 KB across `libsgtap.so`, `sgwebd.tcl`, and `index.html`; well within 12K's ~2.4–3.9 MB free margin).
- **Kill switches preserved:** `/customer/mod/sgtilt_disable`, `/customer/mod/sgpeel_disable`, `/customer/mod/sglayer_disable`, and `TILT2` remain unchanged and authoritative.
- **Dashboard element IDs:** All new inputs/controls in `#spcard` / `#dlcard` / `#tspdpanel` MUST use unique IDs verified against `mods/customer/mod/www/index.html` before deployment.

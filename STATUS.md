# Project Status (`saturn-4-Ultra-12K-16K-CFW`)

**Branch:** `main` | **Mod version:** `RELEASE V1.11` | **Test printer:** 12K Rev B (`s4u12k_revB`, `V1.5.4B`, `HAS_HEATER=0`, FPGA UV `hw_id=4`)

## OpenSpec State
- **Active changes (`openspec/changes/`):** `tilt-control-architecture` (6/8 tasks — Phases 1–3 released in `v1.11`; Phase 4 optional telemetry & live print verification pending)
- **Main specs (`openspec/specs/`):** `multi-target-firmware`
- **Last archived:** `2026-12-06-add-s4u16k-revb-and-12k-v154b`

## Supported Targets (4/4 Complete)
- `s4u12k_revB` (`V1.5.4B`, `3ds006s`, FPGA UV `hw_id=4`, no heater) — **active test build** (`VARIANT=normal`)
- `s4u12k_revA` (`V1.5.3`, `3ds006`, SoC UV `hw_id=0`, no heater) — supported
- `s4u16k_revA` (`V1.5.9`, `3dbs009`, SoC UV `hw_id=0`, heater) — supported (`CPU_PATCH=1`, `MULTIEXPO=1`)
- `s4u16k_revB` (`V1.5.7B`, `3dbs009s`, FPGA UV `hw_id=4`, heater) — supported (`CPU_PATCH=1`, `MULTIEXPO=1`)

## Recently Completed *(keep last 3–5; full history in git log & OpenSpec archive)*
- **Release `v1.11` (Tilt Control Geometry Gate Redesign):** Added 3-mode Geometry Gate (`Off` / `Multi-part (zones >= 2)` / `Always`), recalibrated `sp_geom_angle()` without redundant `+0.5*win_deg` padding, added tunable `Geometry scale (50–150%)` slider in `#spcard`, backward-compatible 8/9-field `peel set` API & `SP_FILE` persistence, expanded `sgpeeltest.c`, and documented full Tilt Control architecture in OpenSpec (`tilt-control-architecture`).
- **README & Release `v1.10`:** Updated `README.md` (`What it does` + 4-target build examples); bumped WebGUI to `V1.10`; tuned fresh-install defaults (toggles OFF) for Dynamic Wait, Tilt Speed, and Dynamic Tilt; updated Windows CFW Builder for all 4 targets + OTA guidance.
- **Full 4-Target Support (`04bb71a`):** Added `s4u16k_revB` (`V1.5.7B`, `SG_DSP_PWM_GET`), upgraded `s4u12k_revB` to `V1.5.4B`, verified 906/906 words in `check_addrs.py`.

## Known Gaps
- **12K (`HAS_HEATER=0`):** Dashboard still shows unused vat heater cards.

## Next Steps
1. **Dynamic Tilt Angle** *(needs `openspec-propose`)* — refine/extend angle & stroke control beyond PoC on 12K `V1.5.4B`.
2. **12K Dashboard Cleanup** *(needs `openspec-propose`)* — hide unused vat heater cards when `HAS_HEATER=0`.

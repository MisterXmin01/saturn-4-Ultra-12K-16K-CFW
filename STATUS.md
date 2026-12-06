# Project Status (`saturn-4-Ultra-12K-16K-CFW`)

**Branch:** `main` | **Mod version:** `RELEASE V1.11` | **Test printer:** 12K Rev B (`s4u12k_revB`, `V1.5.4B`, `HAS_HEATER=0`, FPGA UV `hw_id=4`)
**Project plan:** [`openspec/project-plan.md`](openspec/project-plan.md) *(sole high-level plan; do not create OpenSpec change folders)*

## Supported Targets (4/4 Complete)
- `s4u12k_revB` (`V1.5.4B`, `3ds006s`, FPGA UV `hw_id=4`, no heater) — **active test build** (`VARIANT=normal`)
- `s4u12k_revA` (`V1.5.3`, `3ds006`, SoC UV `hw_id=0`, no heater) — supported
- `s4u16k_revA` (`V1.5.9`, `3dbs009`, SoC UV `hw_id=0`, heater) — supported (`CPU_PATCH=1`, `MULTIEXPO=1`)
- `s4u16k_revB` (`V1.5.7B`, `3dbs009s`, FPGA UV `hw_id=4`, heater) — supported (`CPU_PATCH=1`, `MULTIEXPO=1`)

## Recently Completed *(keep last 3–5; full history in git log)*
- **Unified `docs/` Knowledge Base & `AGENTS.md` Policy:** Re-enabled selective reading/updating of `docs/` in `AGENTS.md` (fixing outdated 12K notes) and updated `docs/ARCHITECTURE.md`, `docs/BUILDING.md`, `docs/stock_checksums.txt`, `docs/board_compat.txt`, and `docs/port_12k.txt` with all 4 targets (`16K Rev A/B`, `12K Rev A/B`), Rev B FPGA UV `SG_DSP_PWM_GET`, CS1237 gauge, `sglayer.c`, `sgpeel.c`, `sgfan.c`, and Windows CFW Builder.
- **Simplified Planning Workflow:** Consolidated OpenSpec specs/changes into a single [`openspec/project-plan.md`](openspec/project-plan.md), removed `openspec/changes/`, `openspec/specs/`, and `openspec/config.yaml`, and updated `AGENTS.md` to track all ongoing progress solely in `STATUS.md` (max 80 lines).
- **Release `v1.11` (Tilt Control Geometry Gate Redesign):** Added 3-mode Geometry Gate (`Off` / `Multi-part (zones >= 2)` / `Always`), recalibrated `sp_geom_angle()` without redundant `+0.5*win_deg` padding, added tunable `Geometry scale (50–150%)` slider in `#spcard`, backward-compatible 8/9-field `peel set` API & `SP_FILE` persistence, and expanded `sgpeeltest.c`.
- **README & Release `v1.10`:** Updated `README.md` (`What it does` + 4-target build examples); bumped WebGUI to `V1.10`; tuned fresh-install defaults (toggles OFF) for Dynamic Wait, Tilt Speed, and Dynamic Tilt; updated Windows CFW Builder for all 4 targets + OTA guidance.
- **Full 4-Target Support (`04bb71a`):** Added `s4u16k_revB` (`V1.5.7B`, `SG_DSP_PWM_GET`), upgraded `s4u12k_revB` to `V1.5.4B`, verified 906/906 words in `check_addrs.py`.

## Known Gaps
- **12K (`HAS_HEATER=0`):** Dashboard still shows unused vat heater cards.

## Next Steps
1. **Dynamic Tilt Telemetry & Live Verification:** Optional per-layer stop-reason tags (`shortened`, `gate`, `base`, `full`, `slow`, `obs`) + CSV fields, and live print verification/tuning on 12K Rev B (`V1.5.4B`) for single-object center and multi-part plates.
2. **12K Dashboard Cleanup:** Hide unused vat heater cards when `HAS_HEATER=0`.

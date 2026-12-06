# Project Status (`saturn-4-Ultra-12K-16K-CFW`)

**Branch:** `main` (base commit `cce8bf4`) | **Mod version:** `8.48 RELEASE V1.1.3` (v1.2.0-dev features in progress)

## Supported Targets (Complete 4-Target Matrix)
- **Active test build:** **12K Rev B (`s4u12k_revB`, stock `V1.5.4B`, `zhinengpai-3ds006s`)** — owner's printer, `VARIANT=normal` (FPGA UV PWM `hw_id=4`).
- **12K Rev A (`s4u12k_revA`, `V1.5.3`, `zhinengpai-3ds006`)** — supported (`VARIANT=normal`, SoC UV PWM `hw_id=0`).
- **16K Rev A (`s4u16k_revA`, `V1.5.9`, `zhinengpai-3dbs009`)** — supported (`CPU_PATCH=1`, `MULTIEXPO=1`, `HAS_HEATER=1`, SoC UV PWM `hw_id=0`).
- **16K Rev B (`s4u16k_revB`, `V1.5.7B`, `zhinengpai-3dbs009s`)** — supported (`CPU_PATCH=1`, `MULTIEXPO=1`, `HAS_HEATER=1`, FPGA UV PWM `hw_id=4`).

## Recently Completed
- **Full 4-Target Support (`add-s4u16k-revb-and-12k-v154b`):** Added `s4u16k_revB` (`V1.5.7B`) with FPGA UV PWM duty readback (`SG_DSP_PWM_GET`), upgraded `s4u12k_revB` to `V1.5.4B`, moved all 16K signature tables into `sgaddr.h`, verified 906/906 words in `check_addrs.py` and full `build_mod.sh` builds.
- **OpenSpec Workflow:** Initialized OpenSpec (`v2.3.0`) for Antigravity in `.agents/skills/`, configured `openspec/config.yaml`, and added automatic OpenSpec rules in `AGENTS.md`.
- **Dynamic Wait & Dashboard (`cce8bf4`):** Saved Dynamic Wait N-layer settings in snapshots; added exposure tooltip and layer cycle time.
- **Stability & Snapshots (`cc2df7d`):** Fixed fan PWM glitches, `fork()` mutex deadlock, negative-Z resin profiles, and settings snapshots.
- **Tilt Control & Dynamic Tilt PoC (`0ef852b`, `ecdc392`, `1457955`):** Applied custom tilt speeds & Dynamic Lift in Fast mode (`T_PROFPTR`), added Dynamic Tilt PoC with unified 3-tab Tilt Control UI, fixed `D.h` summary/chart bug.
- **Smart UV Fan PWM (`db3f4fa`):** Added 25 kHz ultrasonic Smart UV Fan PWM controller (OFF by default).

## Known Gaps (12K)
- No built-in vat heater (`HAS_HEATER=0`); dashboard still needs UI cleanup for unused heater cards.

## Next Steps
1. **Dynamic Tilt Angle:** Refine/extend Dynamic Tilt (angle/stroke control) beyond the PoC on 12K `V1.5.4B`.
2. **12K Dashboard Cleanup:** Hide unused vat heater cards when `HAS_HEATER=0`.

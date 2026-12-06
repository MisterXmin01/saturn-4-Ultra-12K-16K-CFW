# Project Status (`saturn-4-Ultra-12K-16K-CFW`)

**Branch:** `main` (base commit `cce8bf4`) | **Mod version:** `8.48 RELEASE V1.1.3` (v1.2.0-dev features in progress)

## Supported Targets & Current Build
- **Active test build:** **12K Rev B (`s4u12k_revB`, stock `V1.5.3B`, `zhinengpai-3ds006s`)** — owner's printer, `VARIANT=normal`.
- **12K Rev A (`s4u12k_revA`, `V1.5.3`, `zhinengpai-3ds006`)** — supported (`VARIANT=normal`).
- **16K Rev A (`s4u16k_revA`, `V1.5.9`, `zhinengpai-3dbs009`)** — supported (`CPU_PATCH=1`, `MULTIEXPO=1`, `HAS_HEATER=1`).
- **16K Rev B (`V1.5.9B`)** — **pending** community board dumps (1-click board dump in Windows CFW Builder).

## Recently Completed
- **Dynamic Wait & Dashboard (`cce8bf4`):** Saved Dynamic Wait N-layer settings in snapshots; added exposure tooltip and layer cycle time.
- **Stability & Snapshots (`cc2df7d`):** Fixed fan PWM glitches, `fork()` mutex deadlock, negative-Z resin profiles, and settings snapshots.
- **Tilt Control & Dynamic Tilt PoC (`0ef852b`, `ecdc392`, `1457955`):** Applied custom tilt speeds & Dynamic Lift in Fast mode (`T_PROFPTR`), added Dynamic Tilt PoC with unified 3-tab Tilt Control UI, fixed `D.h` summary/chart bug.
- **Smart UV Fan PWM (`db3f4fa`):** Added 25 kHz ultrasonic Smart UV Fan PWM controller (OFF by default).
- **Tooling & UX (`2295d96`..`e7a5b08`):** Windows CFW Builder Quick Start, Wi-Fi updates, 1-click board dump, dot/comma decimal support.

## Known Gaps (12K)
- No built-in vat heater (`HAS_HEATER=0`); dashboard still needs UI cleanup for unused heater cards.
- 12K LCD (`11520x5120`) Multi Exposure (`sgmxmask.h`) and 12K `patch_cpu.py` not yet ported.

## Next Steps
1. **Dynamic Tilt Angle:** Refine/extend Dynamic Tilt (angle/stroke control) beyond the PoC on 12K `V1.5.3B`.
2. **16K Rev B (`V1.5.9B`) Support:** Collect community board dumps and add `s4u16k_revB` target definitions & addresses.

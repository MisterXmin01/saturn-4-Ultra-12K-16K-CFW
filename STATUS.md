# Project Status (`saturn-4-Ultra-12K-16K-CFW`)

**Branch:** `main` | **Mod version:** `RELEASE V1.10`

## Supported Targets (Complete 4-Target Matrix)
- **Active test build:** **12K Rev B (`s4u12k_revB`, stock `V1.5.4B`, `zhinengpai-3ds006s`)** — owner's printer, `VARIANT=normal` (FPGA UV PWM `hw_id=4`).
- **12K Rev A (`s4u12k_revA`, `V1.5.3`, `zhinengpai-3ds006`)** — supported (`VARIANT=normal`, SoC UV PWM `hw_id=0`).
- **16K Rev A (`s4u16k_revA`, `V1.5.9`, `zhinengpai-3dbs009`)** — supported (`CPU_PATCH=1`, `MULTIEXPO=1`, `HAS_HEATER=1`, SoC UV PWM `hw_id=0`).
- **16K Rev B (`s4u16k_revB`, `V1.5.7B`, `zhinengpai-3dbs009s`)** — supported (`CPU_PATCH=1`, `MULTIEXPO=1`, `HAS_HEATER=1`, FPGA UV PWM `hw_id=4`).

## Recently Completed
- **README Feature Overview:** Updated `README.md` (`What it does`) with clear descriptions of all dashboard print controls (Resin mixing, Manual Exposure, Resin profile, Cooling Fan 25 kHz PWM, Tilt Custom Speed, Dynamic wait, Dynamic lift, Dynamic Tilt, Slow layers + beep) and aligned 4-target build examples (`12K Rev B V1.5.4B`, `16K Rev B V1.5.7B`).
- **Release `v1.10`:** Updated WebGUI version header to `V1.10`; tuned fresh-install default values (toggles remain OFF) for Dynamic Wait (`15g/1s`, switch L30, `10g/1s`), Tilt Speed (`N=30`, `20/90`, `50/144`, `90`, `144`), and Dynamic Tilt (`40°/110°`, base 30, geometry gate OFF); updated Windows CFW Builder for all 4 targets with older-stock-firmware OTA & Elegoo Download Center guidance.
- **Full 4-Target Support (`04bb71a`):** Added `s4u16k_revB` (`V1.5.7B`) with FPGA UV PWM duty readback (`SG_DSP_PWM_GET`), upgraded `s4u12k_revB` to `V1.5.4B`, verified 906/906 words in `check_addrs.py`.
- **Dynamic Wait & Dashboard (`cce8bf4`):** Saved Dynamic Wait N-layer settings in snapshots; added exposure tooltip and layer cycle time.
- **Stability & Snapshots (`cc2df7d`):** Fixed fan PWM glitches, `fork()` mutex deadlock, negative-Z resin profiles, and settings snapshots.
- **Tilt Control & Dynamic Tilt PoC (`0ef852b`, `ecdc392`, `1457955`):** Applied custom tilt speeds & Dynamic Lift in Fast mode, added Dynamic Tilt PoC with unified 3-tab Tilt Control UI.
- **Smart UV Fan PWM (`db3f4fa`):** Added 25 kHz ultrasonic Smart UV Fan PWM controller (OFF by default).

## Known Gaps (12K)
- No built-in vat heater (`HAS_HEATER=0`); dashboard still needs UI cleanup for unused heater cards.

## Next Steps
1. **Dynamic Tilt Angle:** Refine/extend Dynamic Tilt (angle/stroke control) beyond the PoC on 12K `V1.5.4B`.
2. **12K Dashboard Cleanup:** Hide unused vat heater cards when `HAS_HEATER=0`.

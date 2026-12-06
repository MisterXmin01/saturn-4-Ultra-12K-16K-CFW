# Proposal

## Why

All four Saturn 4 Ultra hardware revisions now have official stock firmware available, including the previously missing **16K Rev B (`V1.5.7B`, `zhinengpai-3dbs009s`)** and the newer **12K Rev B (`V1.5.4B`, `zhinengpai-3ds006s`)**. Adding 16K Rev B and upgrading 12K Rev B to `V1.5.4B` completes full 4-target matrix support on the latest stock firmware for every printer revision, while maintaining a single CFW update image per hardware revision.

## What Changes

- **Add `s4u16k_revB` (`V1.5.7B`, `zhinengpai-3dbs009s`) as a first-class target:**
  - Register `s4u16k_revB` in `tools/targets.py` (`has_heater=1`, `cpu_patch=1`, `has_aa=1`, `has_multiexpo=1`, `15120×6230`, `-DSGTAP_TARGET_S4U16K_REVB`).
  - Add `SGTAP_TARGET_S4U16K_REVB` address and signature tables in `mods/src/sgtap/sgaddr.h` (accounting for the `+0x130` `.text` shift introduced at `0x055150` by `power_off_detect_routine`, while `.data`/`.bss` remain identical to `V1.5.9`) and move/parameterize the remaining inline 16K signature tables (`sgheat.c`, `sgwait.c`, `sgexpo.c`, `sgtilt.c`) so both 16K Rev A and 16K Rev B are verified cleanly.
  - Update `mods/src/sgtap/sgdisp.c` (`dsp_uv_duty_now()`) so `SGTAP_TARGET_S4U16K_REVB` reads UV PWM duty via `SG_DSP_PWM_GET(SG_PWM_UV_CH)` instead of SoC `pwm0` sysfs, matching 16K Rev B's hardware change where UV PWM moved from SoC `pwm0` (`hw_id=0`) to FPGA `pwm0` (`hw_id=4`) in `chitu`'s PWM table (`0x2e16b0`).
  - Add `s4u16k_revB` `V1.5.7B` profile to `tools/patch_cpu.py`, `tools/analysis/check_addrs.py`, and `tools/build_release_patches.py`.
- **Upgrade `s4u12k_revB` from `V1.5.3B` to `V1.5.4B` (single 12K Rev B target):**
  - **BREAKING (target firmware version):** Replace `V1.5.3B` with `V1.5.4B` in `tools/targets.py`, `tools/patch_cpu.py`, `tools/analysis/check_addrs.py`, `tools/build_release_patches.py`, and `mods/src/sgtap/sgaddr.h` (`SG_BOARD` label). Because `V1.5.4B` `chitu` differs from `V1.5.3B` by only 11 bytes in two version/commit strings (zero code/address changes, identical `ChituFPGA.bin` and `ChituGcode.gcode`), all `SGTAP_TARGET_S4U12K_REVB` addresses and signatures remain 100% identical, and one `ChituUpgrade.bin` serves 12K Rev B cleanly.
- **Update project documentation:** Refresh target tables and status in `AGENTS.md` and `STATUS.md`.

### Scope & Constraints
- **In scope:** `s4u16k_revB` (`V1.5.7B`), `s4u12k_revB` (`V1.5.4B`), regression verification of `s4u16k_revA` (`V1.5.9`) and `s4u12k_revA` (`V1.5.3`).
- **Out of scope:** Dashboard HTML (`mods/customer/mod/www/index.html`), new printer features, live printer flashing, or modifying boot/kernel/rootfs partitions.
- **UBIFS / Kill switches / Dashboard impact:**
  - Customer UBIFS image size is unchanged (same stock `customer` volume sizes: ~30.1 MB on 16K Rev B, ~35.9 MB on 12K Rev B).
  - All existing `/customer/mod/<module>_disable` kill switches and `*_sig[]` runtime safety checks remain intact.
  - No dashboard element IDs are added or modified.

## Capabilities

### New Capabilities
- `multi-target-firmware`: Strict 4-target firmware detection, target-specific address/signature verification, CPU busy-loop patching, and hardware-revision-aware UV PWM duty monitoring across all four Saturn 4 Ultra variants (`s4u16k_revA`, `s4u16k_revB`, `s4u12k_revA`, `s4u12k_revB`).

### Modified Capabilities
<!-- None — this is the first capability spec in the repository. -->

## Impact

- `tools/targets.py`, `tools/patch_cpu.py`, `tools/analysis/check_addrs.py`, `tools/build_release_patches.py`
- `mods/src/sgtap/sgaddr.h`, `mods/src/sgtap/sgdisp.c`, `mods/src/sgtap/sgheat.c`, `mods/src/sgtap/sgwait.c`, `mods/src/sgtap/sgexpo.c`, `mods/src/sgtap/sgtilt.c`
- `AGENTS.md`, `STATUS.md`

# Tasks

## 1. Target Registry & CPU Patcher

- [x] 1.1 Register `s4u16k_revB` (`V1.5.7B`, `zhinengpai-3dbs009s`) and update `s4u12k_revB` to `V1.5.4B` (`zhinengpai-3ds006s`) in `tools/targets.py` and `tools/build_release_patches.py`; verify `python3 tools/targets.py detect work/s4u16k_v157B`, `python3 tools/targets.py detect work/s4u12k_v154B`, and that `work/s4u12k_v153B` is rejected.
- [x] 1.2 Add `s4u16k_revB` (`V1.5.7B`) profile and update `s4u12k_revB` SHA-256 (`V1.5.4B`) in `tools/patch_cpu.py`; verify dry-run patching into `/tmp/` succeeds for both `work/s4u16k_v157B` and `work/s4u12k_v154B` stock `chitu` binaries.

## 2. Native C Addresses, Signatures & 16K Rev B UV PWM

- [x] 2.1 Move remaining inline 16K signature tables (`sgheat.c`, `sgwait.c`, `sgexpo.c`, `sgtilt.c`) into `mods/src/sgtap/sgaddr.h`, add the full `SGTAP_TARGET_S4U16K_REVB` (`V1.5.7B`) address/signature section, and update `SG_BOARD` for `SGTAP_TARGET_S4U12K_REVB` (`V1.5.4B`).
- [x] 2.2 Update `mods/src/sgtap/sgdisp.c` (`dsp_uv_duty_now()`) so `SGTAP_TARGET_S4U16K_REVB` reads UV PWM duty via `SG_DSP_PWM_GET(SG_PWM_UV_CH)` (matching FPGA PWM `hw_id=4`), alongside `SGTAP_TARGET_S4U12K_REVB`.
- [x] 2.3 Update `tools/analysis/check_addrs.py` to verify all four targets (`s4u16k_revA`, `s4u16k_revB`, `s4u12k_revA`, `s4u12k_revB` `V1.5.4B`); verify `python3 tools/analysis/check_addrs.py` passes with zero mismatches across all four targets.

## 3. Build Verification & Documentation

- [x] 3.1 Cross-compile `libsgtap.so` (`tools/build_sgtap.sh`) for all four targets (`s4u16k_revA`, `s4u16k_revB`, `s4u12k_revA`, `s4u12k_revB`) with zero warnings and run full `tools/build_mod.sh` builds for `work/s4u16k_v157B` and `work/s4u12k_v154B` (`VARIANT=normal`), verifying `compare_fs.sh` and `MD5SUMS` succeed.
- [x] 3.2 Update target matrix and status in `AGENTS.md` and `STATUS.md` (keeping `STATUS.md` ≤ 40 lines) and confirm all four targets are accurately documented.

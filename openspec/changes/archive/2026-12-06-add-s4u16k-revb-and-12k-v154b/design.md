# Design

## Context

See `proposal.md` for motivation and scope. Binary inspection of the newly unpacked stock images revealed two clean structural properties:
1. **16K Rev B (`V1.5.7B`, `zhinengpai-3dbs009s`) vs 16K Rev A (`V1.5.9`, `zhinengpai-3dbs009`):**
   - `chitu` is built from the same upstream app base (`502a70902`) with a newer SDK (`19cbfb45f`).
   - `.data.rel.ro` (`0x2d16a0`), `.data` (`0x2dfa30`), and `.bss` (`0x2e5958`) have **identical addresses and sizes**.
   - `.text` inserts one ~304-byte function (`power_off_detect_routine`) at `0x055150`, shifting every function at or after `0x055150` by a constant **`+0x130`**.
   - In `.data` at `0x2e16b0`, `chitu`'s PWM channel table changes ch0 (UV) from `hw_id=0` (SoC PWM0) to **`hw_id=4` (FPGA PWM0)** — the exact same Rev A → Rev B UV PWM routing change seen on 12K.
2. **12K Rev B (`V1.5.4B`) vs 12K Rev B (`V1.5.3B`):**
   - `chitu` differs by only **11 bytes** in two version/commit strings (`V1.5.3B` → `V1.5.4B`, `ea94334dc_7c3ac3b96` → `ea94334dc_19cbfb45f`).
   - Zero code instructions, zero addresses, and zero signatures changed. `ChituFPGA.bin` and `ChituGcode.gcode` are bit-identical.

## Goals / Non-Goals

**Goals:**
- Complete 4-target build, patch, and verification support (`s4u16k_revA`, `s4u16k_revB`, `s4u12k_revA`, `s4u12k_revB`) with zero compiler warnings and 100% `check_addrs.py` pass rate.
- Keep one canonical stock firmware per hardware revision (single CFW update image per board revision).
- Ensure UV PWM control and live duty readback work correctly on 16K Rev B's FPGA PWM (`hw_id=4`).

**Non-Goals:**
- Supporting two parallel 12K Rev B targets (`V1.5.3B` and `V1.5.4B`) simultaneously.
- Modifying `mods/customer/mod/www/index.html` or any non-customer partition.

## Decisions

1. **Replace `V1.5.3B` with `V1.5.4B` as the sole `s4u12k_revB` target**
   - *Rationale:* `V1.5.4B` has identical `chitu` machine code, FPGA bitstream, and G-code, so keeping two separate `s4u12k_revB` entries would only duplicate release artifacts and complicate CFW Builder selection without benefit.
   - *Alternative considered:* Registering both `s4u12k_revB_v153B` and `s4u12k_revB_v154B`. Rejected per user preference for a single update file per hardware revision.

2. **Parameterize 16K Rev A/B signatures in `sgaddr.h` (matching the existing 12K pattern)**
   - *Rationale:* Currently `sgheat.c`, `sgwait.c`, `sgexpo.c`, and `sgtilt.c` embed 16K Rev A `*_sig[]` arrays inline when `!defined(SGTAP_TARGET_S4U12K_...)`. Moving those 16K signature tables into `sgaddr.h` (or macro-defining `SG_*_SIG` for both `SGTAP_TARGET_S4U16K_REVA` and `SGTAP_TARGET_S4U16K_REVB`) eliminates hardcoded addresses in `.c` files and lets `check_addrs.py` validate all four targets uniformly.
   - *Alternative considered:* Adding `#ifdef SGTAP_TARGET_S4U16K_REVB` blocks inside each `.c` file. Rejected because scattering target addresses across `.c` files is error-prone and harder to audit.

3. **Reuse `SG_DSP_PWM_GET(SG_PWM_UV_CH)` for 16K Rev B UV duty readback**
   - *Rationale:* In `sgdisp.c:dsp_uv_duty_now()`, guarding with `#if defined(SGTAP_TARGET_S4U12K_REVB) || defined(SGTAP_TARGET_S4U16K_REVB)` queries `chitu`'s own `pwm_get(SG_PWM_UV_CH)`, which reads the FPGA PWM channel (`hw_id=4`) directly. Writing UV PWM already goes through `chitu`'s `pwm_set(SG_PWM_UV_CH, pct)`, which reads `0x2e16b0` automatically.

4. **Add `s4u16k_revB` profile to `tools/patch_cpu.py`**
   - *Rationale:* `ui_loop`/`ui_back`/`usleep_plt` are before `0x055150` (delta `0x0`), while `cam_loop`/`cam_back`/`udp_poll`/`resume_at` are after `0x055150` (delta `+0x130`), and `gap_file` is verified directly from `V1.5.7B`'s `PT_LOAD` program header.

## Risks / Trade-offs

- **[Risk] Unverified runtime behavior on physical 16K Rev B hardware** → Mitigation: Every single address and signature word is verified statically against unpacked `V1.5.7B` `chitu` via `tools/analysis/check_addrs.py`, every module retains runtime `*_sig[]` self-disable and `/customer/mod/<module>_disable` kill switches, and `libsgtap.so` + `ChituUpgrade.bin` are cross-compiled and re-unpack verified (`compare_fs.sh`).
- **[Risk] Existing 12K Rev B `V1.5.3B` users running `stock_restore.sh`** → Mitigation: Document clearly that `s4u12k_revB` now targets `V1.5.4B` (`STOCK_MD5=aefc7970734a940e05863824bade1987`), so stock restore expects the `V1.5.4B` stock image.

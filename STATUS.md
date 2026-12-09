# Project Status (`saturn-4-Ultra-12K-16K-CFW`)

**Branch:** `dashboard-optin-diag-report` (work; `main` = release) | **New PC:** [`docs/NEW_DEVICE.md`](docs/NEW_DEVICE.md) | **Mod version:** `RELEASE V1.11` | **Test printer:** 12K Rev B (`s4u12k_revB`, `V1.5.4B`, `HAS_HEATER=0`, FPGA UV `hw_id=4`)
**Project plan:** [`openspec/project-plan.md`](openspec/project-plan.md) *(sole high-level plan; do not create OpenSpec change folders)*

## Supported Targets (4/4 Complete)
- `s4u12k_revB` (`V1.5.4B`, `3ds006s`, FPGA UV `hw_id=4`, no heater) — **active test build** (`VARIANT=normal`)
- `s4u12k_revA` (`V1.5.3`, `3ds006`, SoC UV `hw_id=0`, no heater) — supported
- `s4u16k_revA` (`V1.5.9`, `3dbs009`, SoC UV `hw_id=0`, heater) — supported (`CPU_PATCH=1`, `MULTIEXPO=1`)
- `s4u16k_revB` (`V1.5.7B`, `3dbs009s`, FPGA UV `hw_id=4`, heater) — supported (`CPU_PATCH=1`, `MULTIEXPO=1`)

## Recently Completed *(keep last 3–5; full history in git log)*
- **Stock image checks (read-only):** new `tools/compare_live.py` (U-Boot env, kernel build, cached image, md5 of every file on the printer vs unpacked stock images; tested offline only). Owner's Elegoo "16K repair" image = V1.5.1recover for the **Rev A** board; the Elegoo website `ChituUpgrade.bin` V1.1.6 is a **12K** image: neither is for the 16K Rev B (`docs/stock_checksums.txt`). "printer state 10" comments corrected to UI page 10 (print page). AI camera: software ruled out on the owner's 16K Rev B (no UVC device on USB), owner asks Elegoo support.
- **Reference survey:** `docs/refs/` (SDCP V3 condensed + real-device notes, `.goo` V3.0 format, upstream Tritorio board reports for 12K V1.5.3 / 16K V1.5.6B and open PR #2 jog/home/resin-level/Stock Mode note + `sgjog.c`, stock USB stick survey), `tools/goo_info.py` (stdlib `.goo` reader, checked on a real file). Deeper RE work stays local (`re_private/`, git-ignored).
- **Dashboard: all machine settings, opt-in gate, diagnostics, terminal, print report (not on a printer yet):** Machine settings card shows every `M5000` line of a machine .gcode (153-entry `MALL` table, view-only rows) and all saved values; opt-in features (`sglog/optin.txt`) lock the new 16K gauge firmware installer (`/api/gaugefw`, images built by `build_mod.sh`) and the web terminal (`/api/term`); Diagnostics card (`/api/diag`, camera findings, "Diagnose…" on the Camera row when sgcam does not answer); Print report from the job CSV (highest pull with layer/height/time/speed, per-layer chart, layer force trace, summary CSV). Tested against a mock printer only.
- **Fixed Wait Times Testing (`sgwtest.c`), Machine Settings (`sgmach.c`/`machlib.tcl`/`index.html`), & Resin Mixing (`sgheat.c`) on 12K:** Relaxed `I205 A` check (`< wt_park`), raised `sg_leveing_ths`/`sg_foregin_triger_ths` upper bounds to `100000` (12K `k ≈ 408`, stock `30000`/`33000`), fixed `H_GUARD_LIM` (`SG_MS_FOREIGN`), added `wt_zlim_lower`/`restore` so `WT_LPRESS` isn't clamped by previous print's `zero_position`, shortened short-Z `fb` margin (`0.5 s`), and added live-Z-position fallback to `sgheat_tick()`.

## Known Gaps
- **12K (`HAS_HEATER=0`):** Dashboard still shows unused vat heater cards.

## Next Steps
1. **Dynamic Tilt Telemetry & Live Verification:** Optional per-layer stop-reason tags (`shortened`, `gate`, `base`, `full`, `slow`, `obs`) + CSV fields, and live print verification/tuning on 12K Rev B (`V1.5.4B`) for single-object center and multi-part plates.
2. **12K Dashboard Cleanup:** Hide unused vat heater cards when `HAS_HEATER=0`.
3. **New dashboard parts on a printer:** live on the owner's 16K Rev B (2026-12-08, patched onto its V1.10 index.html / sgwebd.tcl, backup in sglog/live_backup_20261208/): opt-in, diag (all topics), terminal verified under Jim on a test port, print report verified on a real job log. Open: saved-file layout of `axis_params` / `rotate_param` (MALL keys), gauge installer (no images in a V1.10 build). Camera finding on that printer: uvcvideo loaded but no UVC device on USB (only hub + Wi-Fi), RTSP PLAY gives 0 packets; software ruled out.
4. **16K gauge at 40 Hz:** board patch + probe/revert images built (`tools/gauge_fw.py`, notes in `docs/strain_gauge_board_fw.txt` "40 Hz PATCH"), NOT flashed. Next: owner's go for step 1 (probe image) on the 16K Rev B; stage 2 in libsgtap = shorten chitu's partial-frame usleep (Rev B RA `0x7ea68`) for >= 40/s, runtime NRISE 4 and gauge sync off when the gauge is fast. 80/120 readings/s: design only (640 Hz + IIR K=3 on the board, libsgtap paces chitu's poll loop), end of the same note.
5. **Dynamic Retract (force-limited tilt release):** design only, see [`docs/dynamic_retract.txt`](docs/dynamic_retract.txt). Read-only RE first (is-idle op / move timeout, stock ramp registers, hold current), then `sgfl.c` + host test, VMAX arbiter in `sgtilt.c`, observe mode on 12K Rev B.
6. **Rev B stock image:** V1.5.7B needed as a reference (Elegoo's OTA server refuses non x.x.x versions: `tools/fetch_stock.py <ip>` from the owner's printer or a local file). Port candidate: upstream PR #2 (`docs/refs/upstream_tritorio/`).

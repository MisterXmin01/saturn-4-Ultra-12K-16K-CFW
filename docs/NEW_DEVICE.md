# Continuing on another device

Snapshot written 2026-12-09. For the current task list read [`STATUS.md`](../STATUS.md); for how things work read
[`ARCHITECTURE.md`](ARCHITECTURE.md) and [`BUILDING.md`](BUILDING.md). This file only lists what does **not** travel with git.

## 1. Get the code
```bash
git clone https://github.com/MisterXmin01/saturn-4-Ultra-12K-16K-CFW.git
cd saturn-4-Ultra-12K-16K-CFW
git remote add upstream https://github.com/Patrykvel/saturn-4-Ultra-12K-16K-CFW.git
git checkout dashboard-optin-diag-report      # active work branch (not merged into main, no PR yet)
```
Branches: `main` = last released state (RELEASE V1.11 + improved 16K gauge firmware notes);
`dashboard-optin-diag-report` = machine-settings / opt-in / diagnostics / terminal / print-report dashboard work
plus the 40 Hz and 80/120 Hz gauge notes (`docs/strain_gauge_board_fw.txt`).

### Picking up the same branch (every time you switch PC)
Already cloned on the other PC? Then only:
```bash
git fetch origin
git switch dashboard-optin-diag-report        # first time: creates the local branch tracking origin/...
git pull --ff-only                            # get what the other PC pushed
```
Before leaving a PC: `git status` (nothing left over), commit, `git push`. Never work on both PCs without pushing/pulling
in between; if `git pull --ff-only` refuses, both sides committed: `git pull --rebase`, fix conflicts, push.
New branch for new work: `git switch -c <name>` then `git push -u origin <name>` (the other PC then uses `git switch <name>`).
Get upstream changes: `git fetch upstream && git merge upstream/main` (on `main`, then merge `main` into your branch).
Line endings: on Windows keep `git config core.autocrlf true` (or `input` in WSL) so shell/Tcl files stay LF in the repo.

With Claude Code on the new PC: open the repo folder; it reads `CLAUDE.md` / `AGENTS.md` itself. Tell it
"read STATUS.md and docs/NEW_DEVICE.md, continue on branch dashboard-optin-diag-report". Its memory from the old PC is not
synced: §4 and §5 hold that knowledge.

## 2. What is NOT in git (recreate it)
| Missing | Why | How to get it back |
|---|---|---|
| `work/<target>/` (unpacked stock firmware) | Elegoo files | download the stock `.bin` for your printer, `tools/unpack.py ... --extract-fs` (BUILDING.md §2; md5s in `docs/stock_checksums.txt`). Unpack on Linux/WSL ext4, not on `/mnt/c`. |
| `.venv/`, cross compiler, mtd-utils, ... | toolchain | `tools/setup_env.sh --all` (Linux/WSL2) |
| `mods/customer/mod/shadow` | password hash | `tools/mkshadow.sh work/<target>` (BUILDING.md §3). Use the same password as before or the next flash changes the printer's login. Never write the password into a file or chat. |
| `build/sgtap/`, `out/<n>_.../` | build output | `AA=1 tools/build_sgtap.sh`, `VARIANT=normal tools/build_mod.sh <n>_<name>_normal` |
| `build/gauge_fw/{1_probe,2_40hz,3_revert,stock}` | patched Elegoo gauge firmware | get the stock gauge file (md5 `b6979fd4...`) from `work/<16k target>/fs/customer/resources/` or `curl http://<ip>:3030/customer/resources/upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin`, then `tools/gauge_fw.py build <stock> build/gauge_fw`. Expected md5: probe `c232b499...`, 40hz `5f37676d...`, revert `3ae2cca4...` |
| `Saturn4Ultra_OTA/`, `backups/` | Elegoo files / printer backups | not needed for development |
| Claude Code memory (`~/.claude/projects/.../memory/`) | per-machine | its two notes are copied into §4 and §5 below |

Headless Chrome (dashboard tests, manual screenshots) and Pillow (manual) are separate installs.

## 3. Where work stopped
* Dashboard features on this branch are tested against a mock printer and patched live onto the owner's 16K (§4).
  Open: saved-file layout of `axis_params` / `rotate_param` (MALL keys); the gauge installer has no images in a V1.10 build.
* 16K gauge 40 Hz: images built (§2), **nothing flashed**. Next step needs the owner's go: install `1_probe`, full power cycle.
* 16K gauge 80/120 readings/s: design only (end of `docs/strain_gauge_board_fw.txt`): 640 Hz ADC + IIR filter (K = 3)
  on the board, libsgtap paces chitu's poll-loop `usleep`s. Rev A V1.5.9 call-site addresses still to find.
* Everything else: `STATUS.md` "Next Steps".

## 4. The owner's printer (check again before touching it)
* Saturn 4 Ultra **16K Rev B** (stock V1.5.7B base) running build `rel_v1.10_s4u16k_revB_normal` (2026-12-06) – older than
  repo HEAD. Its `index.html` = commit `cce8bf4`, `sgwebd.tcl` = `cc2df7d`, `libsgtap.so` md5 `46459c94...`.
  **A live deploy applies only the new diff** (`git diff <that commit> HEAD -- file`) onto those files, never HEAD's whole file
  (a HEAD page on the V1.10 library can break cards). Check `/customer/mod/BUILD` and md5s first: the owner may have updated.
* 2026-12-08: opt-in / diagnostics / terminal / print-report page + helper deployed live; originals in
  `/media/mmcblk0p2/sglog/live_backup_20261208/`.
* Camera: `uvcvideo` loaded but no UVC device on USB (only hub + AIC8800 Wi-Fi); RTSP PLAY gives 0 packets.
* Gauge file on it is the stock 1.1.0 (md5 `b6979fd4...`) that `tools/gauge_fw.py` expects.
* Telnet password: ask the owner each session; it only goes into `TPW=` of one command.

## 5. Windows / Git Bash pitfalls
* `tools/tsh.py` uploads (`TPUT=a=/customer/...,b=/tmp/...`) **silently upload nothing** from Git Bash: it rewrites the remote
  paths into Windows paths. Prefix `MSYS_NO_PATHCONV=1` and call the script by a `C:/...` path.
* Python passed through a Bash heredoc collapsed `\\` to `\` (broke a Jim comment in `sgwebd.tcl`). Use `chr(92)` or an editor.
* Before deploying `sgwebd.tcl`, stage it on a test port first (copy `machlib.tcl` next to it):
  `SGWEBD_PORT=18080 SGWEBD_CSVDIR=/tmp/sgt/sglog SGWEBD_SHADOW=/customer/mod/shadow jimsh /tmp/sgt/sgwebd.tcl`
* Building images needs Linux or WSL2 (ext4). `tools/win_builder/` is the Windows GUI builder for end users.
* `gh` is not installed on the old PC; open the PR on github.com or install `gh`.

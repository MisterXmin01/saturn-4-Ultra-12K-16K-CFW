#!/usr/bin/env python3
"""Saturn 4 Ultra CFW Builder — Standalone Windows GUI (CFW Dark Rounded Theme).

Connects to an Elegoo Saturn 4 Ultra (12K Rev A / 12K Rev B / 16K Rev A / 16K Rev B) over LAN,
probes its hardware revision, downloads & verifies the printer's cached stock
ChituUpgrade.bin, applies the bundled customer-volume-only binary delta patch in
pure Python (zero WSL / Linux / external tools needed), and optionally writes
ChituUpgrade.bin to a FAT32 USB stick with full read-back MD5 verification.

If an older stock firmware is detected on a supported printer, guides the user to
update via OTA or Elegoo's Firmware Download Center. If an unknown revision is
detected, offers a one-click read-only stock firmware + board report dumper so
users can share their firmware dump to request porting support.
"""

import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser
from tkinter import filedialog, messagebox

import customtkinter as ctk

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

import core  # noqa: E402

APP_TITLE = "Saturn 4 Ultra CFW Builder"

# Exact color palette sampled from mods/customer/mod/www/index.html
BG = "#000000"
CARD = "#1a1a1a"
CARD2 = "#232323"
CARD_BD = "#262626"
LINE = "#2c2c2c"
INPUT_BG = "#111111"
INPUT_BD = "#3a3a3a"
INK = "#ffffff"
INK2 = "#b4b4b4"
MUTED = "#8f8f8f"
GREEN = "#79d853"
GREEN_HOV = "#8fe36a"
GREEN_TXT = "#0b1a05"
ON_BG = "#1f3a17"
ON_TXT = "#8fe36a"
BTN_BG = "#2e2e2e"
BTN_HOV = "#3c3c3c"
BTN_BD = "#3f3f3f"
BTN_DIS = "#222222"
WARN = "#f0b429"
WARN_HOV = "#f6c653"
WARN_BG = "#2a2310"
WARN_TXT = "#1a1200"
BAD = "#ff5c5c"
ERR_BG = "#2a1414"
DOT_OFF = "#4e4e4e"


class CFWBuilderApp(ctk.CTk):
    def __init__(self, patches_dir: str | None = None) -> None:
        ctk.set_appearance_mode("dark")
        ctk.set_default_color_theme("green")
        super().__init__(fg_color=BG)

        self.title(APP_TITLE)
        self.minsize(780, 740)
        self.geometry("830x800")

        self._q: queue.Queue = queue.Queue()
        self._busy = False
        self._cancel_flag = False
        self._manifest: dict | None = None
        self._patches_dir: str = ""
        self._probe: dict | None = None
        self._local_stock: dict | None = None
        self._built: dict | None = None
        self._work_tmp = tempfile.mkdtemp(prefix="s4u_cfw_builder_")
        self._usb_drives: list[dict] = []

        self._build_ui()
        self._load_manifest(patches_dir)
        self._refresh_usb_drives()
        self.after(60, self._poll_queue)
        self.protocol("WM_DELETE_WINDOW", self._on_close)

    def _on_close(self) -> None:
        if self._busy:
            if not messagebox.askyesno(
                APP_TITLE,
                "An operation is currently running. Cancel and close?",
                parent=self,
            ):
                return
            self._cancel_flag = True
        try:
            shutil.rmtree(self._work_tmp, ignore_errors=True)
        except Exception:
            pass
        self.destroy()

    # ---------- Reusable CFW-styled widgets ----------

    def _make_card(self, parent, title: str) -> ctk.CTkFrame:
        card = ctk.CTkFrame(
            parent,
            fg_color=CARD,
            border_color=CARD_BD,
            border_width=1,
            corner_radius=14,
        )
        card.pack(fill="x", pady=(0, 10))
        ctk.CTkLabel(
            card,
            text=title.upper(),
            text_color=MUTED,
            font=ctk.CTkFont(family="Segoe UI", size=11, weight="bold"),
            anchor="w",
        ).pack(fill="x", padx=16, pady=(12, 6))
        return card

    def _pill_btn(
        self,
        parent,
        text: str,
        command,
        kind: str = "secondary",
        state: str = "normal",
        width: int = 0,
    ) -> ctk.CTkButton:
        if kind == "primary":
            fg, hov, txt, bw, bc = GREEN, GREEN_HOV, GREEN_TXT, 0, GREEN
        elif kind == "warn":
            fg, hov, txt, bw, bc = WARN, WARN_HOV, WARN_TXT, 0, WARN
        else:
            fg, hov, txt, bw, bc = BTN_BG, BTN_HOV, INK, 1, BTN_BD
        kw = dict(
            text=text,
            command=command,
            fg_color=fg,
            hover_color=hov,
            text_color=txt,
            text_color_disabled="#666666",
            border_width=bw,
            border_color=bc,
            corner_radius=18,
            height=36,
            font=ctk.CTkFont(family="Segoe UI", size=12, weight="bold"),
            state=state,
        )
        if width > 0:
            kw["width"] = width
        return ctk.CTkButton(parent, **kw)

    def _status_chip(self, parent, label: str) -> ctk.CTkLabel:
        chip = ctk.CTkFrame(parent, fg_color="transparent")
        chip.pack(side="left", padx=(0, 14))
        dot = ctk.CTkLabel(
            chip,
            text="●",
            text_color=DOT_OFF,
            font=ctk.CTkFont(size=12),
            width=14,
        )
        dot.pack(side="left")
        ctk.CTkLabel(
            chip,
            text=label,
            text_color=INK2,
            font=ctk.CTkFont(family="Segoe UI", size=12),
        ).pack(side="left", padx=(3, 0))
        return dot

    def _build_ui(self) -> None:
        wrap = ctk.CTkFrame(self, fg_color=BG)
        wrap.pack(fill="both", expand=True, padx=18, pady=14)

        # Header + CFW status chips
        hdr = ctk.CTkFrame(wrap, fg_color="transparent")
        hdr.pack(fill="x", pady=(0, 4))
        ctk.CTkLabel(
            hdr,
            text=APP_TITLE,
            text_color=INK,
            font=ctk.CTkFont(family="Segoe UI", size=20, weight="bold"),
        ).pack(side="left")

        self.badge_release = ctk.CTkLabel(
            hdr,
            text="Loading patches...",
            fg_color=ON_BG,
            text_color=ON_TXT,
            corner_radius=12,
            padx=12,
            pady=4,
            font=ctk.CTkFont(family="Segoe UI", size=11, weight="bold"),
        )
        self.badge_release.pack(side="right")

        chips = ctk.CTkFrame(wrap, fg_color="transparent")
        chips.pack(fill="x", pady=(0, 10))
        self.dot_printer = self._status_chip(chips, "Printer")
        self.dot_patches = self._status_chip(chips, "Patches")
        self.dot_usb = self._status_chip(chips, "FAT32 USB")

        # ---------- Card 1: Printer Connection ----------
        c1 = self._make_card(wrap, "1. Printer Connection (or Local Stock Firmware)")
        r1 = ctk.CTkFrame(c1, fg_color="transparent")
        r1.pack(fill="x", padx=16, pady=(0, 10))

        ctk.CTkLabel(
            r1, text="Printer IP", text_color=INK2, font=ctk.CTkFont(family="Segoe UI", size=12)
        ).pack(side="left", padx=(0, 8))

        self.var_ip = ctk.StringVar()
        self.ent_ip = ctk.CTkEntry(
            r1,
            textvariable=self.var_ip,
            placeholder_text="192.168.1.42",
            fg_color=INPUT_BG,
            border_color=INPUT_BD,
            border_width=1,
            text_color=INK,
            corner_radius=12,
            height=36,
            width=165,
            font=ctk.CTkFont(family="Consolas", size=13),
        )
        self.ent_ip.pack(side="left", padx=(0, 8))
        self.ent_ip.bind("<Return>", lambda _e: self._on_probe())

        self.btn_check = self._pill_btn(r1, "Connect & Check", self._on_probe, kind="primary")
        self.btn_check.pack(side="left", padx=(0, 6))
        self.btn_discover = self._pill_btn(r1, "Auto-Discover LAN", self._on_discover)
        self.btn_discover.pack(side="left", padx=(0, 6))
        self.btn_local = self._pill_btn(r1, "Local Stock .bin...", self._on_pick_local)
        self.btn_local.pack(side="right")

        # Detected printer info box
        self.info_box = ctk.CTkFrame(
            c1, fg_color=CARD2, border_color=LINE, border_width=1, corner_radius=12
        )
        self.info_box.pack(fill="x", padx=16, pady=(0, 12))

        self.lbl_status = ctk.CTkLabel(
            self.info_box,
            text="Enter your printer's IP address (or click Auto-Discover LAN) to inspect its firmware.",
            text_color=INK2,
            font=ctk.CTkFont(family="Segoe UI", size=13, weight="bold"),
            anchor="w",
            justify="left",
            wraplength=730,
        )
        self.lbl_status.pack(fill="x", padx=12, pady=(10, 2))

        self.lbl_details = ctk.CTkLabel(
            self.info_box,
            text="",
            text_color=INK2,
            font=ctk.CTkFont(family="Consolas", size=11),
            anchor="w",
            justify="left",
            wraplength=730,
        )
        self.lbl_details.pack(fill="x", padx=12, pady=(0, 10))

        # Unsupported / outdated revision action bar (shown only when firmware does not match)
        self.unsup_bar = ctk.CTkFrame(c1, fg_color="transparent")
        self.btn_elegoo_fw = self._pill_btn(
            self.unsup_bar,
            "Open Elegoo Firmware Download Center",
            self._on_open_elegoo_fw,
            kind="warn",
        )
        self.btn_elegoo_fw.pack(side="left", padx=(0, 8))
        self.btn_dump_fw = self._pill_btn(
            self.unsup_bar,
            "Dump Stock Firmware & Report (for Porting)",
            self._on_dump_unsupported,
            kind="warn",
        )
        self.btn_dump_fw.pack(side="left", padx=(0, 8))
        self.btn_report = self._pill_btn(
            self.unsup_bar, "Save Report Only...", self._on_board_report, kind="secondary"
        )
        self.btn_report.pack(side="left")

        # ---------- Card 2: Download & Build CFW ----------
        c2 = self._make_card(wrap, "2. Download Stock Firmware & Build Verified CFW")
        r2 = ctk.CTkFrame(c2, fg_color="transparent")
        r2.pack(fill="x", padx=16, pady=(0, 10))

        self.btn_build = self._pill_btn(
            r2, "Download Stock & Build CFW", self._on_build, kind="primary", state="disabled"
        )
        self.btn_build.pack(side="left")

        self.btn_cancel = self._pill_btn(
            r2, "Cancel", self._on_cancel, kind="secondary", state="disabled"
        )
        self.btn_cancel.pack(side="left", padx=(8, 0))

        self.lbl_prog = ctk.CTkLabel(
            r2,
            text="Waiting for supported printer...",
            text_color=MUTED,
            font=ctk.CTkFont(family="Segoe UI", size=12),
        )
        self.lbl_prog.pack(side="right")

        self.pbar = ctk.CTkProgressBar(
            c2,
            fg_color=CARD2,
            progress_color=GREEN,
            corner_radius=8,
            height=10,
        )
        self.pbar.set(0.0)
        self.pbar.pack(fill="x", padx=16, pady=(0, 14))

        # ---------- Advanced: local "next step" build + opt-in system partitions ----------
        adv = ctk.CTkFrame(c2, fg_color="transparent")
        adv.pack(fill="x", padx=16, pady=(0, 12))
        self._adv_paths: dict[str, str | None] = {"customer": None, "kernel": None, "rootfs": None}
        self._adv_labels: dict[str, ctk.CTkLabel] = {}
        self.var_system = ctk.BooleanVar(value=False)

        def file_row(key: str, title: str, types):
            row = ctk.CTkFrame(adv, fg_color="transparent")
            row.pack(fill="x", pady=(2, 0))
            btn = self._pill_btn(row, title, lambda: self._on_pick_part(key, types), kind="secondary")
            btn.pack(side="left")
            clr = self._pill_btn(row, "Clear", lambda: self._on_pick_part(key, None), kind="secondary")
            clr.pack(side="left", padx=(6, 0))
            lbl = ctk.CTkLabel(row, text="(not set)", text_color=MUTED,
                               font=ctk.CTkFont(family="Segoe UI", size=11), anchor="w")
            lbl.pack(side="left", padx=(10, 0))
            self._adv_labels[key] = lbl
            return btn, clr

        ctk.CTkLabel(
            adv,
            text="Advanced: build the next step from your own files (leave empty for the release build).",
            text_color=MUTED, font=ctk.CTkFont(family="Segoe UI", size=12), anchor="w",
        ).pack(fill="x")
        file_row("customer", "Own customer.ubifs...", [("UBIFS image", "*.ubifs *.bin"), ("All files", "*.*")])
        self.chk_system = ctk.CTkCheckBox(
            adv,
            text="Also write system partitions (kernel / rootfs) - advanced, outside the customer volume",
            variable=self.var_system, command=self._on_toggle_system,
        )
        self.chk_system.pack(fill="x", pady=(6, 0))
        self._sys_btns = []
        self._sys_btns += file_row("kernel", "Kernel uImage...", [("uImage", "*.bin *.img uImage*"), ("All files", "*.*")])
        self._sys_btns += file_row("rootfs", "rootfs.ubifs...", [("UBIFS image", "*.ubifs *.bin"), ("All files", "*.*")])
        self._on_toggle_system()

        # ---------- Card 3: Output & Safe FAT32 USB Copy ----------
        c3 = self._make_card(wrap, "3. Save or Flash to FAT32 USB Stick (MD5 Verified)")

        self.lbl_out = ctk.CTkLabel(
            c3,
            text="Build a CFW image first. Only the customer volume is modified (bootloader, kernel & rootfs stay stock) "
                 "unless you opt in to system partitions under Advanced; bootloader, layout and U-Boot settings are never written.",
            text_color=MUTED,
            font=ctk.CTkFont(family="Segoe UI", size=12),
            anchor="w",
            justify="left",
            wraplength=740,
        )
        self.lbl_out.pack(fill="x", padx=16, pady=(0, 10))

        usb_row = ctk.CTkFrame(c3, fg_color="transparent")
        usb_row.pack(fill="x", padx=16, pady=(0, 10))

        ctk.CTkLabel(
            usb_row, text="USB Drive", text_color=INK2, font=ctk.CTkFont(family="Segoe UI", size=12)
        ).pack(side="left", padx=(0, 8))

        self.var_usb = ctk.StringVar(value="(No removable USB drives detected)")
        self.opt_usb = ctk.CTkOptionMenu(
            usb_row,
            variable=self.var_usb,
            values=["(No removable USB drives detected)"],
            fg_color=INPUT_BG,
            button_color=BTN_BG,
            button_hover_color=BTN_HOV,
            dropdown_fg_color=CARD2,
            dropdown_hover_color=BTN_HOV,
            text_color=INK,
            corner_radius=14,
            height=36,
            width=310,
            font=ctk.CTkFont(family="Segoe UI", size=12),
        )
        self.opt_usb.pack(side="left", padx=(0, 8))

        self.btn_usb_ref = self._pill_btn(usb_row, "Refresh", self._refresh_usb_drives)
        self.btn_usb_ref.pack(side="left", padx=(0, 8))

        self.btn_usb_write = self._pill_btn(
            usb_row, "Copy to USB & Verify MD5", self._on_write_usb, kind="primary", state="disabled"
        )
        self.btn_usb_write.pack(side="right")

        save_row = ctk.CTkFrame(c3, fg_color="transparent")
        save_row.pack(fill="x", padx=16, pady=(0, 8))

        self.btn_save_as = self._pill_btn(
            save_row, "Save ChituUpgrade.bin As...", self._on_save_as, state="disabled"
        )
        self.btn_save_as.pack(side="left", padx=(0, 8))
        self.btn_copy_md5 = self._pill_btn(
            save_row, "Copy MD5", self._on_copy_md5, state="disabled"
        )
        self.btn_copy_md5.pack(side="left", padx=(0, 8))
        self.btn_open_dir = self._pill_btn(
            save_row, "Open Output Folder", self._on_open_dir, state="disabled"
        )
        self.btn_open_dir.pack(side="left")

        ctk.CTkLabel(
            c3,
            text="After USB flashing finishes, always perform a full physical power cycle (switch OFF, then ON). Future updates can be installed directly via WebGUI Settings -> Update CFW.",
            text_color=MUTED,
            font=ctk.CTkFont(family="Segoe UI", size=11),
            anchor="w",
            justify="left",
            wraplength=740,
        ).pack(fill="x", padx=16, pady=(2, 12))

        # ---------- Card 4: Activity Log ----------
        c4 = self._make_card(wrap, "Activity Log")
        c4.pack(fill="both", expand=True, pady=(0, 0))
        self.txt_log = ctk.CTkTextbox(
            c4,
            fg_color=INPUT_BG,
            border_color=LINE,
            border_width=1,
            text_color=INK2,
            corner_radius=12,
            font=ctk.CTkFont(family="Consolas", size=11),
            height=130,
            state="disabled",
            wrap="word",
        )
        self.txt_log.pack(fill="both", expand=True, padx=16, pady=(0, 14))

    # ---------- Helpers & queue dispatch ----------

    def _log(self, msg: str) -> None:
        ts = time.strftime("%H:%M:%S")
        self.txt_log.configure(state="normal")
        self.txt_log.insert("end", f"[{ts}] {msg}\n")
        self.txt_log.see("end")
        self.txt_log.configure(state="disabled")

    def _set_busy(self, busy: bool, cancellable: bool = False) -> None:
        self._busy = busy
        st = "disabled" if busy else "normal"
        self.ent_ip.configure(state=st)
        self.btn_check.configure(state=st)
        self.btn_discover.configure(state=st)
        self.btn_local.configure(state=st)
        self.btn_usb_ref.configure(state=st)
        self.btn_elegoo_fw.configure(state=st)
        self.btn_dump_fw.configure(state=st)
        self.btn_report.configure(state=st)
        self.btn_cancel.configure(state="normal" if (busy and cancellable) else "disabled")
        if busy:
            self.btn_build.configure(state="disabled")
            self.btn_usb_write.configure(state="disabled")
            self.btn_save_as.configure(state="disabled")
            self.btn_copy_md5.configure(state="disabled")
            self.btn_open_dir.configure(state="disabled")
        else:
            self._sync_action_buttons()

    def _sync_action_buttons(self) -> None:
        can_build = bool(
            self._manifest
            and (
                (self._probe and self._probe.get("matched_target"))
                or (self._local_stock and self._local_stock.get("matched_target"))
            )
        )
        self.btn_build.configure(state="normal" if can_build else "disabled")
        has_out = bool(self._built and os.path.isfile(self._built["path"]))
        self.btn_save_as.configure(state="normal" if has_out else "disabled")
        self.btn_copy_md5.configure(state="normal" if has_out else "disabled")
        self.btn_open_dir.configure(state="normal" if has_out else "disabled")
        has_fat32 = any(d["is_fat32"] for d in self._usb_drives)
        self.btn_usb_write.configure(state="normal" if (has_out and has_fat32) else "disabled")
        self.dot_usb.configure(text_color=GREEN if has_fat32 else DOT_OFF)

    def _load_manifest(self, patches_dir: str | None) -> None:
        try:
            self._manifest, self._patches_dir = core.load_manifest(patches_dir)
            targets = self._manifest.get("targets", [])
            tag = self._manifest.get("release_tag", "CFW")
            names = ", ".join(t["target_id"] for t in targets)
            self.badge_release.configure(text=f"{tag} · {len(targets)} targets", fg_color=ON_BG, text_color=ON_TXT)
            self.dot_patches.configure(text_color=GREEN)
            self._log(f"Loaded patch manifest ({tag}, built {self._manifest.get('built_utc', '')}): {names}")
        except Exception as e:
            try:
                self._manifest, self._patches_dir = core.local_manifest(), patches_dir or ""
            except Exception as e2:  # targets.py missing too
                self._manifest = None
                self.badge_release.configure(text="No patches bundled", fg_color=ERR_BG, text_color=BAD)
                self.dot_patches.configure(text_color=BAD)
                self._log(f"ERROR loading patches: {e}; local targets: {e2}")
                messagebox.showerror(APP_TITLE, f"Could not load CFW patch manifest:\n{e}", parent=self)
                return
            self.badge_release.configure(text="Local build mode", fg_color=ERR_BG, text_color=MUTED)
            self.dot_patches.configure(text_color=MUTED)
            self._log(f"No release patches ({e}).")
            self._log("Local build mode: choose your own customer.ubifs under Advanced to build.")

    def _poll_queue(self) -> None:
        try:
            while True:
                kind, payload = self._q.get_nowait()
                if kind == "log":
                    self._log(payload)
                elif kind == "prog":
                    frac, text = payload
                    self.pbar.set(max(0.0, min(1.0, frac)))
                    self.lbl_prog.configure(text=text)
                elif kind == "done":
                    fn, arg = payload
                    fn(arg)
        except queue.Empty:
            pass
        self.after(60, self._poll_queue)

    def _run_bg(self, fn, on_done, cancellable: bool = False) -> None:
        self._cancel_flag = False
        self._set_busy(True, cancellable=cancellable)

        def worker():
            try:
                res = fn()
                self._q.put(("done", (on_done, (True, res))))
            except Exception as e:
                self._q.put(("done", (on_done, (False, e))))

        threading.Thread(target=worker, daemon=True).start()

    def _on_open_elegoo_fw(self) -> None:
        self._log(f"Opening Elegoo Firmware Download Center: {core.ELEGOO_FW_URL}")
        try:
            webbrowser.open(core.ELEGOO_FW_URL)
        except Exception as e:
            self._log(f"Could not open browser: {e}")

    def _open_folder(self, folder: str) -> None:
        try:
            if sys.platform == "win32":
                os.startfile(folder)  # type: ignore[attr-defined]
            elif sys.platform == "darwin":
                subprocess.Popen(["open", folder])
            else:
                subprocess.Popen(["xdg-open", folder])
        except Exception as e:
            self._log(f"Could not open folder: {e}")

    # ---------- Step 1: Discover / Probe / Local Stock ----------

    def _on_discover(self) -> None:
        self._log("Scanning local network for Elegoo Saturn 4 Ultra printers (SDCP UDP :3000)...")
        self.pbar.set(0.0)
        self.lbl_prog.configure(text="Scanning LAN...")

        def task():
            return core.discover_printers(timeout=2.5)

        def done(res):
            ok, data = res
            self._set_busy(False)
            self.lbl_prog.configure(text="Idle")
            if not ok:
                self._log(f"LAN scan error: {data}")
                return
            if not data:
                self._log("No printers responded to SDCP broadcast. Enter the printer's IP address manually.")
                messagebox.showinfo(
                    APP_TITLE,
                    "No Elegoo printers responded to the LAN broadcast.\n\n"
                    "Make sure the printer is powered on and connected to the same Wi-Fi/LAN, "
                    "then enter its IP address manually (check Settings -> Network on the printer screen).",
                    parent=self,
                )
                return
            for p in data:
                self._log(f"Found printer: {p['name']} at {p['ip']} (FW {p['fw'] or '?'})")
            if len(data) == 1:
                self.var_ip.set(data[0]["ip"])
                self._on_probe()
            else:
                self._pick_discovered_dialog(data)

        self._run_bg(task, done)

    def _pick_discovered_dialog(self, printers: list[dict]) -> None:
        dlg = ctk.CTkToplevel(self)
        dlg.title("Select Printer")
        dlg.configure(fg_color=BG)
        dlg.geometry("460x280")
        dlg.transient(self)
        dlg.grab_set()

        ctk.CTkLabel(
            dlg,
            text="Select a printer found on your network:",
            text_color=INK,
            font=ctk.CTkFont(family="Segoe UI", size=13, weight="bold"),
        ).pack(padx=16, pady=(14, 10), anchor="w")

        box = ctk.CTkScrollableFrame(dlg, fg_color=CARD, corner_radius=12)
        box.pack(fill="both", expand=True, padx=16, pady=(0, 12))

        for p in printers:
            label = f"{p['ip']}   ·   {p['name']} ({p['fw'] or 'unknown FW'})"
            self._pill_btn(
                box,
                label,
                lambda ip=p["ip"]: (self.var_ip.set(ip), dlg.destroy(), self._on_probe()),
                kind="secondary",
            ).pack(fill="x", pady=4, padx=4)

        self._pill_btn(dlg, "Cancel", dlg.destroy, kind="secondary").pack(pady=(0, 12))

    def _on_probe(self) -> None:
        ip = self.var_ip.get().strip()
        if not ip:
            messagebox.showwarning(APP_TITLE, "Please enter your printer's IP address.", parent=self)
            return
        self._local_stock = None
        self._probe = None
        self.unsup_bar.pack_forget()
        self.dot_printer.configure(text_color=WARN)
        self._log(f"Connecting to {ip}:3030 (read-only probe)...")
        self.lbl_prog.configure(text=f"Probing {ip}...")

        def task():
            return core.probe_printer(ip, self._manifest)

        def done(res):
            ok, data = res
            self._set_busy(False)
            self.lbl_prog.configure(text="Ready")
            if not ok:
                self.dot_printer.configure(text_color=BAD)
                self.info_box.configure(fg_color=ERR_BG, border_color="#5a2626")
                self.lbl_status.configure(text=f"Connection failed: {data}", text_color=BAD)
                self.lbl_details.configure(text="")
                self._log(f"Probe failed: {data}")
                return

            self._probe = data
            t = data.get("matched_target")
            cfw_note = f"CFW installed ({data['cfw_build'] or data['cfw_target']})" if data["cfw_installed"] else "Stock firmware"
            sz_mb = f"{data['stock_size'] / (1024*1024):.1f} MB" if data["stock_size"] else "unknown"

            if t:
                self.dot_printer.configure(text_color=GREEN)
                self.info_box.configure(fg_color=ON_BG, border_color="#355e28")
                self.lbl_status.configure(
                    text=f"Supported printer detected: {t['label']}", text_color=ON_TXT
                )
                self.lbl_details.configure(
                    text=(
                        f"Target: {t['target_id']}   Board: {data['board']}   Stock FW: {data['stock_version']}\n"
                        f"Status: {cfw_note}   Cached stock image: {sz_mb} (ready to download)"
                    ),
                    text_color=INK,
                )
                self.btn_build.configure(text=f"Download Stock & Build CFW ({t['target_id']})")
                self._log(f"Matched supported target {t['target_id']} ({t['label']}); {cfw_note}.")
            else:
                self.dot_printer.configure(text_color=WARN)
                self.info_box.configure(fg_color=WARN_BG, border_color="#5e4a18")
                bt = data.get("board_target")
                mm = data.get("fw_mismatch", "")
                if bt and mm == "older":
                    self.lbl_status.configure(
                        text=f"Older stock firmware detected: {data['stock_version'] or '?'} (latest required: {bt['stock_version']})",
                        text_color=WARN,
                    )
                    self.lbl_details.configure(
                        text=(
                            f"Printer: {bt['label']}   Board: {data['board']}\n"
                            f"Please update your printer to official Elegoo {bt['stock_version']} via OTA update on the printer screen, "
                            f"or download the firmware from:\n{core.ELEGOO_FW_URL}"
                        ),
                        text_color=INK,
                    )
                    self.btn_elegoo_fw.pack_configure(side="left", padx=(0, 8))
                    self.btn_dump_fw.pack_forget()
                    self.btn_report.pack_configure(side="left")
                    self.unsup_bar.pack(fill="x", padx=16, pady=(0, 12))
                    self._log(
                        f"Older stock firmware ({data['stock_version']}) on {bt['target_id']} — "
                        f"update to {bt['stock_version']} via OTA or {core.ELEGOO_FW_URL}"
                    )
                elif bt:
                    self.lbl_status.configure(
                        text=f"Different stock firmware detected: {data['stock_version'] or '?'} (supported: {bt['stock_version']})",
                        text_color=WARN,
                    )
                    self.lbl_details.configure(
                        text=(
                            f"Printer: {bt['label']}   Board: {data['board']}   Cached stock image: {sz_mb}\n"
                            f"For {bt['stock_version']}, update via OTA or download from {core.ELEGOO_FW_URL}.\n"
                            "If Elegoo released a newer firmware, click 'Dump Stock Firmware & Report' below to request porting support."
                        ),
                        text_color=INK2,
                    )
                    self.btn_elegoo_fw.pack_configure(side="left", padx=(0, 8))
                    self.btn_dump_fw.configure(state="normal" if data.get("has_stock_cache") else "disabled")
                    self.btn_dump_fw.pack_configure(side="left", padx=(0, 8))
                    self.btn_report.pack_configure(side="left")
                    self.unsup_bar.pack(fill="x", padx=16, pady=(0, 12))
                    self._log(f"Firmware version mismatch on {bt['target_id']} ({data['stock_version']} vs {bt['stock_version']}).")
                else:
                    reason = data["error"] or f"Unsupported board/firmware ({data['board'] or '?'} / {data['stock_version'] or '?'})."
                    self.lbl_status.configure(
                        text=f"Unsupported revision detected: {reason}", text_color=WARN
                    )
                    self.lbl_details.configure(
                        text=(
                            f"Board: {data['board'] or 'unknown'}   Stock FW: {data['stock_version'] or 'unknown'}   "
                            f"Cached stock image: {sz_mb}\n"
                            "Click 'Dump Stock Firmware & Report' below to save the untouched stock image and board report so you can send them for porting support."
                        ),
                        text_color=INK2,
                    )
                    self.btn_elegoo_fw.pack_forget()
                    self.btn_dump_fw.configure(state="normal" if data.get("has_stock_cache") else "disabled")
                    self.btn_dump_fw.pack_configure(side="left", padx=(0, 8))
                    self.btn_report.pack_configure(side="left")
                    self.unsup_bar.pack(fill="x", padx=16, pady=(0, 12))
                    self._log(f"Unsupported revision ({data['board'] or '?'} / {data['stock_version'] or '?'}) — ready to dump stock firmware for porting.")
            self._sync_action_buttons()

        self._run_bg(task, done)

    def _on_pick_local(self) -> None:
        if not self._manifest:
            return
        path = filedialog.askopenfilename(
            title="Select Stock ChituUpgrade.bin",
            filetypes=[("Firmware images", "*.bin"), ("All files", "*.*")],
            parent=self,
        )
        if not path:
            return
        self._probe = None
        self._local_stock = None
        self.unsup_bar.pack_forget()
        self._log(f"Checking local stock image: {path}")

        def task():
            return core.identify_stock_file(
                path, self._manifest, progress_cb=lambda f, m: self._q.put(("prog", (f, m)))
            )

        def done(res):
            ok, data = res
            self._set_busy(False)
            self.pbar.set(0.0)
            self.lbl_prog.configure(text="Ready")
            if not ok:
                self.dot_printer.configure(text_color=BAD)
                self.info_box.configure(fg_color=ERR_BG, border_color="#5a2626")
                self.lbl_status.configure(text=f"Invalid stock file: {data}", text_color=BAD)
                self.lbl_details.configure(text="")
                self._log(f"Local stock check failed: {data}")
                return
            self._local_stock = data
            t = data.get("matched_target")
            if t:
                self.dot_printer.configure(text_color=GREEN)
                self.info_box.configure(fg_color=ON_BG, border_color="#355e28")
                self.lbl_status.configure(text=f"Verified stock image: {t['label']}", text_color=ON_TXT)
                self.lbl_details.configure(
                    text=(
                        f"Target: {t['target_id']}   Board: {data['board']}   Stock FW: {data['stock_version']}\n"
                        f"File: {os.path.basename(data['path'])}   MD5: {data['md5']}"
                    ),
                    text_color=INK,
                )
                self.btn_build.configure(text=f"Build CFW ({t['target_id']})")
                self._log(f"Verified local stock file for {t['target_id']} (MD5 {data['md5']}).")
            else:
                self.dot_printer.configure(text_color=WARN)
                self.info_box.configure(fg_color=WARN_BG, border_color="#5e4a18")
                bt = data.get("board_target")
                mm = data.get("fw_mismatch", "")
                if bt and mm == "older":
                    self.lbl_status.configure(
                        text=f"Older stock firmware image: {data['stock_version'] or '?'} (latest required: {bt['stock_version']})",
                        text_color=WARN,
                    )
                    self.lbl_details.configure(
                        text=(
                            f"Board: {data['board']} ({bt['label']})   MD5: {data['md5']}\n"
                            f"Please update your printer to official Elegoo {bt['stock_version']} via OTA, "
                            f"or download the latest firmware from:\n{core.ELEGOO_FW_URL}"
                        ),
                        text_color=INK,
                    )
                    self.btn_elegoo_fw.pack_configure(side="left", padx=(0, 8))
                    self.btn_dump_fw.pack_forget()
                    self.btn_report.pack_forget()
                    self.unsup_bar.pack(fill="x", padx=16, pady=(0, 12))
                    self._log(
                        f"Local stock file is older ({data['stock_version']} vs {bt['stock_version']}) — "
                        f"download latest from {core.ELEGOO_FW_URL}"
                    )
                else:
                    self.lbl_status.configure(
                        text=f"Unrecognized stock firmware ({data['board'] or '?'} / {data['stock_version'] or '?'}).",
                        text_color=WARN,
                    )
                    self.lbl_details.configure(
                        text=f"MD5: {data['md5']}   Size: {data['size']:,} bytes\n"
                        f"Only verified latest stock images are accepted. Official downloads: {core.ELEGOO_FW_URL}",
                        text_color=INK2,
                    )
                    self.btn_elegoo_fw.pack_configure(side="left", padx=(0, 8))
                    self.btn_dump_fw.pack_forget()
                    self.btn_report.pack_forget()
                    self.unsup_bar.pack(fill="x", padx=16, pady=(0, 12))
                    self._log(f"Local stock image did not match any supported target (MD5 {data['md5']}).")
            self._sync_action_buttons()

        self._run_bg(task, done)

    # ---------- Unsupported Printer: Dump Stock Firmware + Board Report ----------

    def _on_dump_unsupported(self) -> None:
        if not self._probe:
            return
        ip = self._probe["ip"]
        board = self._probe.get("board") or "unknown"
        ver = self._probe.get("stock_version") or "unknown"
        dl = os.path.join(os.path.expanduser("~"), "Downloads")
        base = dl if os.path.isdir(dl) else os.path.expanduser("~")
        default_dir = os.path.join(base, f"Saturn4Ultra-Dump_{board}_{ver}")

        chosen = filedialog.askdirectory(
            title="Choose Folder to Save Stock Firmware Dump & Board Report",
            initialdir=base,
            parent=self,
        )
        out_dir = os.path.join(chosen, f"Saturn4Ultra-Dump_{board}_{ver}") if chosen else default_dir
        if not chosen:
            return

        self.pbar.set(0.0)
        self._log(f"Dumping untouched stock firmware & board report from {ip} ({board} / {ver})...")

        def task():
            return core.dump_unsupported_firmware(
                ip,
                out_dir,
                board=board,
                stock_version=ver,
                progress_cb=lambda f, m: self._q.put(("prog", (f, m))),
                cancel_check=lambda: self._cancel_flag,
            )

        def done(res):
            ok, data = res
            self._set_busy(False)
            if not ok:
                self.pbar.set(0.0)
                self.lbl_prog.configure(text="Dump failed")
                self._log(f"Firmware dump failed: {data}")
                if not isinstance(data, InterruptedError):
                    messagebox.showerror(APP_TITLE, f"Firmware dump failed:\n\n{data}", parent=self)
                return
            self.pbar.set(1.0)
            self.lbl_prog.configure(text="Stock firmware dumped OK")
            self._log(
                f"DUMP COMPLETE: {data['bin_path']} ({data['size']:,} B, MD5 {data['md5']}) + {os.path.basename(data['report_path'])}"
            )
            self._open_folder(data["out_dir"])
            messagebox.showinfo(
                APP_TITLE,
                "Untouched stock firmware and board report saved successfully!\n\n"
                f"Folder: {data['out_dir']}\n"
                f"Firmware: {data['bin_name']} ({data['size']:,} bytes)\n"
                f"MD5: {data['md5']}\n"
                f"Report: {os.path.basename(data['report_path'])}\n\n"
                "You can share these files with the project maintainer to request CFW support for this printer revision.",
                parent=self,
            )

        self._run_bg(task, done, cancellable=True)

    def _on_board_report(self) -> None:
        if not self._probe:
            return
        ip = self._probe["ip"]
        out = filedialog.asksaveasfilename(
            title="Save Read-Only Board Report",
            initialfile=f"board_report_{ip.replace('.', '_')}.txt",
            defaultextension=".txt",
            filetypes=[("Text files", "*.txt")],
            parent=self,
        )
        if not out:
            return
        self._log(f"Collecting read-only board report from {ip}...")

        def task():
            return core.save_board_report(ip, out, progress_cb=lambda f, m: self._q.put(("prog", (f, m))))

        def done(res):
            ok, data = res
            self._set_busy(False)
            self.pbar.set(1.0 if ok else 0.0)
            if ok:
                self._log(f"Board report saved to {data}")
                messagebox.showinfo(APP_TITLE, f"Board report saved to:\n{data}", parent=self)
            else:
                self._log(f"Board report failed: {data}")
                messagebox.showerror(APP_TITLE, f"Board report failed:\n{data}", parent=self)

        self._run_bg(task, done)

    # ---------- Step 2: Download Stock + Build Verified CFW ----------

    def _on_cancel(self) -> None:
        self._cancel_flag = True
        self._log("Cancellation requested...")

    def _default_output_dir(self, target_id: str) -> str:
        dl = os.path.join(os.path.expanduser("~"), "Downloads")
        base = dl if os.path.isdir(dl) else os.path.expanduser("~")
        return os.path.join(base, "Saturn4Ultra-CFW", target_id)

    def _on_pick_part(self, key: str, types) -> None:
        path = None
        if types is not None:
            path = filedialog.askopenfilename(parent=self, title=f"Choose {key} image", filetypes=types) or None
            if not path:
                return
        self._adv_paths[key] = path
        self._adv_labels[key].configure(
            text=(f"{os.path.basename(path)} ({os.path.getsize(path):,} B)" if path else "(not set)"),
            text_color=ON_TXT if path else MUTED,
        )
        if path:
            self._log(f"Advanced: {key} = {path}")

    def _on_toggle_system(self) -> None:
        on = bool(self.var_system.get())
        for b in self._sys_btns:
            b.configure(state="normal" if on else "disabled")
        if not on:
            for k in ("kernel", "rootfs"):
                self._on_pick_part(k, None)

    def _confirm_system(self) -> bool:
        parts = [k for k in ("kernel", "rootfs") if self._adv_paths.get(k)]
        if not parts:
            return True
        return messagebox.askyesno(
            APP_TITLE,
            "You chose to replace: " + ", ".join(parts) + ".\n\n"
            "These are outside the customer volume. The bootloader, partition layout and U-Boot "
            "settings are never written, so a stock ChituUpgrade.bin on a USB stick still recovers "
            "the printer (power-cycle with the stick inserted). A new kernel only goes to KERNEL; "
            "RECOVERY keeps the stock kernel and is used automatically if the new one fails its checksum.\n\n"
            "A rootfs or kernel that boots but does not work still needs that USB recovery.\n\nBuild it?",
            parent=self,
        )

    def _on_build(self) -> None:
        if not self._manifest:
            return
        if not self._confirm_system():
            return
        adv = dict(self._adv_paths)
        allow_system = bool(self.var_system.get())
        from_printer = self._probe is not None and self._probe.get("matched_target") is not None
        from_local = self._local_stock is not None and self._local_stock.get("matched_target") is not None
        if not (from_printer or from_local):
            return

        target = self._probe["matched_target"] if from_printer else self._local_stock["matched_target"]
        tid = target["target_id"]
        out_dir = self._default_output_dir(tid)
        out_cfw = os.path.join(out_dir, "ChituUpgrade.bin")
        stock_backup = os.path.join(out_dir, f"stock_backup_{tid}_{target['stock_version']}.bin")

        self.pbar.set(0.0)
        self._built = None
        self._log(f"Starting CFW build for {tid} ({target['label']})...")

        def task():
            os.makedirs(out_dir, exist_ok=True)
            if from_printer:
                ip = self._probe["ip"]
                stock_path = stock_backup
                reuse = False
                if os.path.isfile(stock_path) and os.path.getsize(stock_path) == target["stock_size"]:
                    self._q.put(("log", f"Checking existing stock backup: {stock_path}"))
                    h = core.hash_file(
                        stock_path,
                        progress_cb=lambda f, m: self._q.put(("prog", (0.2 * f, "Checking cached stock backup..."))),
                    )
                    if h["md5"] == target["stock_md5"] and core._sha_ok(target, "stock_sha256", h["sha256"]):
                        reuse = True
                        self._q.put(("log", "Existing stock backup verified OK — skipping download."))

                if not reuse:
                    self._q.put(("log", f"Downloading stock firmware from http://{ip}:3030/media/mmcblk0p1/ChituUpgrade.bin..."))
                    dl_info = core.fetch_stock_firmware(
                        ip,
                        stock_path,
                        progress_cb=lambda f, m: self._q.put(("prog", (0.65 * f, m))),
                        cancel_check=lambda: self._cancel_flag,
                    )
                    self._q.put(("log", f"Downloaded {dl_info['size']:,} bytes (MD5 {dl_info['md5']})."))
                    if dl_info["md5"] != target["stock_md5"] or not core._sha_ok(target, "stock_sha256", dl_info["sha256"]):
                        raise ValueError(
                            f"Downloaded stock image checksum mismatch!\n"
                            f"Expected MD5 {target['stock_md5']}, got {dl_info['md5']}.\n"
                            "Refusing to patch an unverified image."
                        )
                    self._q.put(("log", f"Stock firmware verified OK and backed up to {stock_path}"))
                base_frac = 0.65
            else:
                stock_path = self._local_stock["path"]
                base_frac = 0.05

            res = core.build_cfw_image(
                stock_path,
                out_cfw,
                target,
                self._patches_dir,
                progress_cb=lambda f, m: self._q.put(("prog", (base_frac + (1.0 - base_frac) * f, m))),
                customer_path=adv["customer"],
                kernel_path=adv["kernel"] if allow_system else None,
                rootfs_path=adv["rootfs"] if allow_system else None,
                allow_system=allow_system,
            )
            if res["build"] == "custom":
                self._q.put(("log", "Custom build: sections " + ", ".join(res["sections"])))
            web_name = target.get("webgui_update_file")
            if web_name:
                web_src = os.path.join(self._patches_dir, web_name)
                if os.path.isfile(web_src):
                    shutil.copy2(web_src, os.path.join(out_dir, web_name))
            with open(os.path.join(out_dir, "MD5SUMS"), "w", encoding="utf-8") as mf:
                mf.write(f"{res['md5']}  ChituUpgrade.bin\n")
            return res

        def done(res):
            ok, data = res
            self._set_busy(False)
            if not ok:
                self.pbar.set(0.0)
                self.lbl_prog.configure(text="Failed")
                self._log(f"Build error: {data}")
                if not isinstance(data, InterruptedError):
                    messagebox.showerror(APP_TITLE, f"CFW build failed:\n\n{data}", parent=self)
                return

            self._built = data
            self.pbar.set(1.0)
            self.lbl_prog.configure(text="Build complete & verified")
            pw_hint = self._manifest.get("default_password_hint", "")
            self.lbl_out.configure(
                text=(
                    f"Verified CFW ready: {data['path']}\n"
                    f"Target: {data['label']}   Size: {data['size']:,} B   MD5: {data['md5']}"
                    + (f"\nInitial dashboard password: {pw_hint}" if pw_hint else "")
                ),
                text_color=ON_TXT,
            )
            self._log(f"SUCCESS: {data['path']} ({data['size']:,} B, MD5 {data['md5']})")
            self._refresh_usb_drives()
            self._sync_action_buttons()

        self._run_bg(task, done, cancellable=from_printer)

    # ---------- Step 3: USB Copy + Verify / Save As ----------

    def _refresh_usb_drives(self) -> None:
        self._usb_drives = core.list_fat32_usb_drives()
        labels = []
        for d in self._usb_drives:
            gb = d["free_bytes"] / (1024 ** 3)
            tag = "FAT32" if d["is_fat32"] else f"{d['fs']} (NOT FAT32!)"
            labels.append(f"{d['root']}  {d['label']}  [{tag}, {gb:.1f} GB free]")
        if not labels:
            msg = "(No removable USB drives detected)" if sys.platform == "win32" else "(USB auto-detect is Windows-only)"
            self.opt_usb.configure(values=[msg])
            self.var_usb.set(msg)
        else:
            self.opt_usb.configure(values=labels)
            fat_idx = next((i for i, d in enumerate(self._usb_drives) if d["is_fat32"]), 0)
            self.var_usb.set(labels[fat_idx])
        self._sync_action_buttons()

    def _selected_usb_drive(self) -> dict | None:
        if not self._usb_drives:
            return None
        cur = self.var_usb.get()
        for d in self._usb_drives:
            if cur.startswith(d["root"]):
                return d
        return self._usb_drives[0]

    def _on_write_usb(self) -> None:
        if not self._built:
            return
        drv = self._selected_usb_drive()
        if not drv:
            return
        if not drv["is_fat32"]:
            messagebox.showerror(
                APP_TITLE,
                f"Drive {drv['root']} is formatted as {drv['fs']}.\n\n"
                "The Saturn 4 Ultra bootloader ONLY reads FAT32 USB sticks. "
                "Please format the USB stick as FAT32 first.",
                parent=self,
            )
            return
        dest = os.path.join(drv["root"], "ChituUpgrade.bin")
        if os.path.exists(dest):
            if not messagebox.askyesno(
                APP_TITLE,
                f"{dest} already exists on this USB stick.\n\nOverwrite it with the new CFW image?",
                parent=self,
            ):
                return

        self._log(f"Writing ChituUpgrade.bin to {dest} and verifying MD5...")
        self.pbar.set(0.0)

        def task():
            return core.copy_to_usb_and_verify(
                self._built["path"],
                drv["root"],
                self._built["md5"],
                progress_cb=lambda f, m: self._q.put(("prog", (f, m))),
            )

        def done(res):
            ok, data = res
            self._set_busy(False)
            if not ok:
                self.pbar.set(0.0)
                self.lbl_prog.configure(text="USB verification failed")
                self._log(f"USB write/verify FAILED: {data}")
                messagebox.showerror(APP_TITLE, str(data), parent=self)
                return
            self.pbar.set(1.0)
            self.lbl_prog.configure(text="USB stick verified OK")
            self._log(f"USB VERIFIED OK: {data['dest']} (MD5 {data['md5']})")
            messagebox.showinfo(
                APP_TITLE,
                f"ChituUpgrade.bin was copied to {data['dest']} and read back with a 100% MD5 match!\n\n"
                f"MD5: {data['md5']}\n\n"
                "Next steps:\n"
                "1. Safely eject the USB stick from Windows.\n"
                "2. Power off the printer, insert the USB stick, and power on.\n"
                "3. Wait for the update bar to complete.\n"
                "4. Unplug the USB stick and do a full physical power cycle (switch OFF, then ON).\n"
                "5. Open http://<printer-ip>/ in your browser and change the default password.",
                parent=self,
            )

        self._run_bg(task, done)

    def _on_save_as(self) -> None:
        if not self._built:
            return
        dest = filedialog.asksaveasfilename(
            title="Save ChituUpgrade.bin",
            initialfile="ChituUpgrade.bin",
            defaultextension=".bin",
            filetypes=[("Firmware image", "*.bin")],
            parent=self,
        )
        if not dest:
            return
        try:
            shutil.copy2(self._built["path"], dest)
            h = core.hash_file(dest)
            if h["md5"] != self._built["md5"]:
                raise IOError("Copied file MD5 mismatch!")
            self._log(f"Saved & verified: {dest} (MD5 {h['md5']})")
            messagebox.showinfo(APP_TITLE, f"Saved and MD5-verified:\n{dest}\n\nMD5: {h['md5']}", parent=self)
        except Exception as e:
            self._log(f"Save failed: {e}")
            messagebox.showerror(APP_TITLE, f"Save failed:\n{e}", parent=self)

    def _on_copy_md5(self) -> None:
        if not self._built:
            return
        self.clipboard_clear()
        self.clipboard_append(self._built["md5"])
        self._log(f"Copied MD5 to clipboard: {self._built['md5']}")

    def _on_open_dir(self) -> None:
        if not self._built:
            return
        self._open_folder(os.path.dirname(self._built["path"]))


def main() -> None:
    pdir = sys.argv[1] if len(sys.argv) > 1 else None
    app = CFWBuilderApp(patches_dir=pdir)
    app.mainloop()


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Saturn 4 Ultra CFW Builder — Standalone Windows GUI (English).

Connects to an Elegoo Saturn 4 Ultra (12K Rev A / 12K Rev B / 16K Rev A) over LAN,
probes its hardware revision, downloads & verifies the printer's cached stock
ChituUpgrade.bin, applies the bundled customer-volume-only binary delta patch in
pure Python (zero WSL / Linux / external tools needed), and optionally writes
ChituUpgrade.bin to a FAT32 USB stick with full read-back MD5 verification.
"""

import ctypes
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

import core  # noqa: E402

APP_TITLE = "Saturn 4 Ultra CFW Builder"

# Dark modern palette matching the printer WebGUI
BG = "#121417"
CARD = "#1a1d22"
CARD_ALT = "#21252c"
BORDER = "#2d333d"
INK = "#eef1f5"
INK2 = "#9aa4b2"
ACCENT = "#79d853"
ACCENT_DARK = "#5fb83e"
WARN = "#f0a943"
ERR = "#f06565"
BTN_BG = "#282e37"
BTN_HOV = "#343c47"


def enable_windows_dpi_awareness() -> None:
    if sys.platform != "win32":
        return
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except Exception:
        try:
            ctypes.windll.user32.SetProcessDPIAware()
        except Exception:
            pass


class CFWBuilderApp(tk.Tk):
    def __init__(self, patches_dir: str | None = None) -> None:
        super().__init__()
        self.title(APP_TITLE)
        self.configure(bg=BG)
        self.minsize(720, 680)
        self.geometry("780x760")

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

        self._setup_styles()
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

    def _setup_styles(self) -> None:
        style = ttk.Style(self)
        try:
            style.theme_use("clam")
        except Exception:
            pass

        style.configure(".", background=BG, foreground=INK, font=("Segoe UI", 10))
        style.configure("Card.TFrame", background=CARD, relief="flat")
        style.configure("CardTitle.TLabel", background=CARD, foreground=INK2, font=("Segoe UI", 9, "bold"))
        style.configure("CardText.TLabel", background=CARD, foreground=INK, font=("Segoe UI", 10))
        style.configure("Muted.TLabel", background=CARD, foreground=INK2, font=("Segoe UI", 9))
        style.configure("Ok.TLabel", background=CARD, foreground=ACCENT, font=("Segoe UI", 10, "bold"))
        style.configure("Warn.TLabel", background=CARD, foreground=WARN, font=("Segoe UI", 10, "bold"))
        style.configure("Err.TLabel", background=CARD, foreground=ERR, font=("Segoe UI", 10, "bold"))
        style.configure("Mono.TLabel", background=CARD, foreground=INK, font=("Consolas", 9))

        style.configure(
            "TEntry",
            fieldbackground=CARD_ALT,
            foreground=INK,
            insertcolor=INK,
            bordercolor=BORDER,
            lightcolor=BORDER,
            darkcolor=BORDER,
            padding=(8, 6),
        )
        style.configure(
            "TCombobox",
            fieldbackground=CARD_ALT,
            background=BTN_BG,
            foreground=INK,
            arrowcolor=INK,
            bordercolor=BORDER,
            padding=(6, 5),
        )
        style.map(
            "TCombobox",
            fieldbackground=[("readonly", CARD_ALT)],
            selectbackground=[("readonly", CARD_ALT)],
            selectforeground=[("readonly", INK)],
        )

        style.configure(
            "Secondary.TButton",
            background=BTN_BG,
            foreground=INK,
            bordercolor=BORDER,
            padding=(12, 6),
            font=("Segoe UI", 9, "bold"),
        )
        style.map(
            "Secondary.TButton",
            background=[("active", BTN_HOV), ("disabled", CARD_ALT)],
            foreground=[("disabled", "#66707d")],
        )

        style.configure(
            "Primary.TButton",
            background=ACCENT,
            foreground="#0e140b",
            bordercolor=ACCENT_DARK,
            padding=(14, 7),
            font=("Segoe UI", 10, "bold"),
        )
        style.map(
            "Primary.TButton",
            background=[("active", "#8ee26b"), ("disabled", "#2e3b2a")],
            foreground=[("disabled", "#687863")],
        )

        style.configure(
            "Horizontal.TProgressbar",
            troughcolor=CARD_ALT,
            background=ACCENT,
            bordercolor=BORDER,
            lightcolor=ACCENT,
            darkcolor=ACCENT,
            thickness=10,
        )

    def _card(self, parent, title: str) -> ttk.Frame:
        outer = tk.Frame(parent, bg=CARD, highlightbackground=BORDER, highlightthickness=1, bd=0)
        outer.pack(fill="x", pady=(0, 10))
        inner = ttk.Frame(outer, style="Card.TFrame", padding=(14, 10))
        inner.pack(fill="x")
        ttk.Label(inner, text=title.upper(), style="CardTitle.TLabel").pack(anchor="w", pady=(0, 6))
        return inner

    def _build_ui(self) -> None:
        wrap = tk.Frame(self, bg=BG)
        wrap.pack(fill="both", expand=True, padx=16, pady=14)

        # Header
        hdr = tk.Frame(wrap, bg=BG)
        hdr.pack(fill="x", pady=(0, 10))
        tk.Label(
            hdr, text=APP_TITLE, bg=BG, fg=INK, font=("Segoe UI", 16, "bold")
        ).pack(side="left")
        self.lbl_release = tk.Label(
            hdr, text="Loading patches...", bg=CARD, fg=ACCENT,
            font=("Segoe UI", 9, "bold"), padx=10, pady=4,
            highlightbackground=BORDER, highlightthickness=1,
        )
        self.lbl_release.pack(side="right")

        # Step 1: Connect to Printer / Local Stock File
        c1 = self._card(wrap, "1. Printer Connection (or Local Stock Firmware)")
        row1 = ttk.Frame(c1, style="Card.TFrame")
        row1.pack(fill="x")
        ttk.Label(row1, text="Printer IP:", style="CardText.TLabel").pack(side="left", padx=(0, 8))
        self.var_ip = tk.StringVar()
        self.ent_ip = ttk.Entry(row1, textvariable=self.var_ip, width=20)
        self.ent_ip.pack(side="left", padx=(0, 8))
        self.ent_ip.bind("<Return>", lambda _e: self._on_probe())

        self.btn_check = ttk.Button(row1, text="Connect & Check", style="Primary.TButton", command=self._on_probe)
        self.btn_check.pack(side="left", padx=(0, 6))
        self.btn_discover = ttk.Button(row1, text="Auto-Discover LAN", style="Secondary.TButton", command=self._on_discover)
        self.btn_discover.pack(side="left", padx=(0, 6))
        self.btn_local = ttk.Button(row1, text="Use Local Stock .bin...", style="Secondary.TButton", command=self._on_pick_local)
        self.btn_local.pack(side="right")

        # Detected printer summary
        info_grid = tk.Frame(c1, bg=CARD_ALT, highlightbackground=BORDER, highlightthickness=1)
        info_grid.pack(fill="x", pady=(10, 0))
        ig = tk.Frame(info_grid, bg=CARD_ALT)
        ig.pack(fill="x", padx=10, pady=8)

        self.lbl_status = tk.Label(
            ig,
            text="Enter your printer's IP address (or click Auto-Discover LAN) to inspect its firmware.",
            bg=CARD_ALT, fg=INK2, font=("Segoe UI", 10), anchor="w", justify="left",
        )
        self.lbl_status.pack(fill="x")
        self.lbl_details = tk.Label(
            ig, text="", bg=CARD_ALT, fg=INK2, font=("Consolas", 9), anchor="w", justify="left"
        )
        self.lbl_details.pack(fill="x", pady=(3, 0))

        self.btn_report = ttk.Button(
            c1, text="Save Read-Only Board Report...", style="Secondary.TButton", command=self._on_board_report
        )
        # Packed only when an unsupported printer is detected

        # Step 2: Download & Build CFW
        c2 = self._card(wrap, "2. Download Stock Firmware & Build Verified CFW")
        row2 = ttk.Frame(c2, style="Card.TFrame")
        row2.pack(fill="x")
        self.btn_build = ttk.Button(
            row2,
            text="Download Stock & Build CFW",
            style="Primary.TButton",
            command=self._on_build,
            state="disabled",
        )
        self.btn_build.pack(side="left")
        self.btn_cancel = ttk.Button(
            row2, text="Cancel", style="Secondary.TButton", command=self._on_cancel, state="disabled"
        )
        self.btn_cancel.pack(side="left", padx=(8, 0))
        self.lbl_prog = ttk.Label(row2, text="Waiting for supported printer...", style="Muted.TLabel")
        self.lbl_prog.pack(side="right")

        self.pbar = ttk.Progressbar(c2, mode="determinate", maximum=100.0)
        self.pbar.pack(fill="x", pady=(10, 0))

        # Step 3: Output & Safe FAT32 USB Copy
        c3 = self._card(wrap, "3. Save or Flash to FAT32 USB Stick (MD5 Verified)")
        self.lbl_out = ttk.Label(
            c3,
            text="Build a CFW image first. The output replaces ONLY the customer partition (bootloader, kernel & rootfs stay stock).",
            style="Muted.TLabel",
            wraplength=700,
        )
        self.lbl_out.pack(anchor="w", pady=(0, 8))

        usb_row = ttk.Frame(c3, style="Card.TFrame")
        usb_row.pack(fill="x", pady=(0, 8))
        ttk.Label(usb_row, text="USB Drive (FAT32):", style="CardText.TLabel").pack(side="left", padx=(0, 8))
        self.var_usb = tk.StringVar()
        self.cmb_usb = ttk.Combobox(usb_row, textvariable=self.var_usb, state="readonly", width=34)
        self.cmb_usb.pack(side="left", padx=(0, 6))
        self.btn_usb_ref = ttk.Button(usb_row, text="Refresh", style="Secondary.TButton", command=self._refresh_usb_drives)
        self.btn_usb_ref.pack(side="left", padx=(0, 6))
        self.btn_usb_write = ttk.Button(
            usb_row, text="Copy to USB & Verify MD5", style="Primary.TButton", command=self._on_write_usb, state="disabled"
        )
        self.btn_usb_write.pack(side="right")

        save_row = ttk.Frame(c3, style="Card.TFrame")
        save_row.pack(fill="x")
        self.btn_save_as = ttk.Button(
            save_row, text="Save ChituUpgrade.bin As...", style="Secondary.TButton", command=self._on_save_as, state="disabled"
        )
        self.btn_save_as.pack(side="left", padx=(0, 8))
        self.btn_copy_md5 = ttk.Button(
            save_row, text="Copy MD5", style="Secondary.TButton", command=self._on_copy_md5, state="disabled"
        )
        self.btn_copy_md5.pack(side="left", padx=(0, 8))
        self.btn_open_dir = ttk.Button(
            save_row, text="Open Output Folder", style="Secondary.TButton", command=self._on_open_dir, state="disabled"
        )
        self.btn_open_dir.pack(side="left")

        self.lbl_post = ttk.Label(
            c3,
            text="After USB flashing finishes, always perform a full physical power cycle (power switch OFF, then ON). Future CFW updates can be installed directly from WebGUI Settings -> Update CFW.",
            style="Muted.TLabel",
            wraplength=700,
        )
        self.lbl_post.pack(anchor="w", pady=(8, 0))

        # Log panel
        c4 = self._card(wrap, "Activity Log")
        log_wrap = tk.Frame(c4, bg=CARD_ALT, highlightbackground=BORDER, highlightthickness=1)
        log_wrap.pack(fill="both", expand=True)
        self.txt_log = tk.Text(
            log_wrap, height=8, bg=CARD_ALT, fg=INK2, insertbackground=INK,
            font=("Consolas", 9), relief="flat", bd=6, state="disabled", wrap="word",
        )
        sb = ttk.Scrollbar(log_wrap, orient="vertical", command=self.txt_log.yview)
        self.txt_log.configure(yscrollcommand=sb.set)
        sb.pack(side="right", fill="y")
        self.txt_log.pack(side="left", fill="both", expand=True)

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

    def _load_manifest(self, patches_dir: str | None) -> None:
        try:
            self._manifest, self._patches_dir = core.load_manifest(patches_dir)
            targets = self._manifest.get("targets", [])
            tag = self._manifest.get("release_tag", "CFW")
            names = ", ".join(t["target_id"] for t in targets)
            self.lbl_release.configure(text=f"{tag} · {len(targets)} targets")
            self._log(f"Loaded patch manifest ({tag}, built {self._manifest.get('built_utc', '')}): {names}")
        except Exception as e:
            self.lbl_release.configure(text="No patches bundled", fg=ERR)
            self._log(f"ERROR loading patches: {e}")
            messagebox.showerror(APP_TITLE, f"Could not load CFW patch manifest:\n{e}", parent=self)

    def _poll_queue(self) -> None:
        try:
            while True:
                kind, payload = self._q.get_nowait()
                if kind == "log":
                    self._log(payload)
                elif kind == "prog":
                    frac, text = payload
                    self.pbar["value"] = max(0.0, min(100.0, frac * 100.0))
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

    # ---------- Step 1: Discover / Probe / Local Stock ----------

    def _on_discover(self) -> None:
        self._log("Scanning local network for Elegoo Saturn 4 Ultra printers (SDCP UDP :3000)...")
        self.pbar["value"] = 0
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
        dlg = tk.Toplevel(self)
        dlg.title("Select Printer")
        dlg.configure(bg=BG)
        dlg.transient(self)
        dlg.grab_set()
        tk.Label(dlg, text="Select a printer found on your network:", bg=BG, fg=INK, font=("Segoe UI", 10, "bold")).pack(
            padx=14, pady=(12, 8), anchor="w"
        )
        lb = tk.Listbox(dlg, bg=CARD_ALT, fg=INK, font=("Consolas", 10), width=52, height=min(8, len(printers)))
        for p in printers:
            lb.insert("end", f"{p['ip']:<16}  {p['name']} ({p['fw'] or 'unknown FW'})")
        lb.selection_set(0)
        lb.pack(padx=14, pady=4, fill="both", expand=True)

        def choose():
            sel = lb.curselection()
            if sel:
                self.var_ip.set(printers[sel[0]]["ip"])
                dlg.destroy()
                self._on_probe()

        bf = tk.Frame(dlg, bg=BG)
        bf.pack(fill="x", padx=14, pady=12)
        ttk.Button(bf, text="Select", style="Primary.TButton", command=choose).pack(side="right")
        ttk.Button(bf, text="Cancel", style="Secondary.TButton", command=dlg.destroy).pack(side="right", padx=(0, 8))

    def _on_probe(self) -> None:
        ip = self.var_ip.get().strip()
        if not ip:
            messagebox.showwarning(APP_TITLE, "Please enter your printer's IP address.", parent=self)
            return
        self._local_stock = None
        self._probe = None
        self.btn_report.pack_forget()
        self._log(f"Connecting to {ip}:3030 (read-only probe)...")
        self.lbl_prog.configure(text=f"Probing {ip}...")

        def task():
            return core.probe_printer(ip, self._manifest)

        def done(res):
            ok, data = res
            self._set_busy(False)
            self.lbl_prog.configure(text="Ready")
            if not ok:
                self.lbl_status.configure(text=f"Connection failed: {data}", fg=ERR)
                self.lbl_details.configure(text="")
                self._log(f"Probe failed: {data}")
                return

            self._probe = data
            t = data.get("matched_target")
            cfw_note = f"CFW installed ({data['cfw_build'] or data['cfw_target']})" if data["cfw_installed"] else "Stock firmware"
            sz_mb = f"{data['stock_size'] / (1024*1024):.1f} MB" if data["stock_size"] else "unknown"

            if t:
                self.lbl_status.configure(
                    text=f"Supported printer detected: {t['label']}", fg=ACCENT
                )
                self.lbl_details.configure(
                    text=(
                        f"Target: {t['target_id']}   Board: {data['board']}   Stock FW: {data['stock_version']}\n"
                        f"Status: {cfw_note}   Cached stock image: {sz_mb} (ready to download)"
                    ),
                    fg=INK,
                )
                self.btn_build.configure(text=f"Download Stock & Build CFW ({t['target_id']})")
                self._log(f"Matched supported target {t['target_id']} ({t['label']}); {cfw_note}.")
            else:
                reason = data["error"] or f"Unsupported board/firmware ({data['board'] or '?'} / {data['stock_version'] or '?'})."
                self.lbl_status.configure(text=f"Cannot build CFW automatically: {reason}", fg=WARN)
                self.lbl_details.configure(
                    text="To request support for this hardware revision, save a read-only board report and attach it to a GitHub issue.",
                    fg=INK2,
                )
                self.btn_report.pack(anchor="w", pady=(8, 0))
                self._log(f"Unsupported or missing stock cache: {reason}")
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
        self.btn_report.pack_forget()
        self._log(f"Checking local stock image: {path}")

        def task():
            return core.identify_stock_file(
                path, self._manifest, progress_cb=lambda f, m: self._q.put(("prog", (f, m)))
            )

        def done(res):
            ok, data = res
            self._set_busy(False)
            self.pbar["value"] = 0
            self.lbl_prog.configure(text="Ready")
            if not ok:
                self.lbl_status.configure(text=f"Invalid stock file: {data}", fg=ERR)
                self.lbl_details.configure(text="")
                self._log(f"Local stock check failed: {data}")
                return
            self._local_stock = data
            t = data.get("matched_target")
            if t:
                self.lbl_status.configure(text=f"Verified stock image: {t['label']}", fg=ACCENT)
                self.lbl_details.configure(
                    text=(
                        f"Target: {t['target_id']}   Board: {data['board']}   Stock FW: {data['stock_version']}\n"
                        f"File: {os.path.basename(data['path'])}   MD5: {data['md5']}"
                    ),
                    fg=INK,
                )
                self.btn_build.configure(text=f"Build CFW ({t['target_id']})")
                self._log(f"Verified local stock file for {t['target_id']} (MD5 {data['md5']}).")
            else:
                self.lbl_status.configure(
                    text=f"Unrecognized stock firmware ({data['board'] or '?'} / {data['stock_version'] or '?'}).",
                    fg=WARN,
                )
                self.lbl_details.configure(
                    text=f"MD5: {data['md5']}   Size: {data['size']:,} bytes\n"
                    "Only verified stock images for supported revisions are accepted.",
                    fg=INK2,
                )
                self._log(f"Local stock image did not match any supported target (MD5 {data['md5']}).")
            self._sync_action_buttons()

        self._run_bg(task, done)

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
            self.pbar["value"] = 100 if ok else 0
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

    def _on_build(self) -> None:
        if not self._manifest:
            return
        from_printer = self._probe is not None and self._probe.get("matched_target") is not None
        from_local = self._local_stock is not None and self._local_stock.get("matched_target") is not None
        if not (from_printer or from_local):
            return

        target = self._probe["matched_target"] if from_printer else self._local_stock["matched_target"]
        tid = target["target_id"]
        out_dir = self._default_output_dir(tid)
        out_cfw = os.path.join(out_dir, "ChituUpgrade.bin")
        stock_backup = os.path.join(out_dir, f"stock_backup_{tid}_{target['stock_version']}.bin")

        self.pbar["value"] = 0
        self._built = None
        self._log(f"Starting CFW build for {tid} ({target['label']})...")

        def task():
            os.makedirs(out_dir, exist_ok=True)
            if from_printer:
                ip = self._probe["ip"]
                # Reuse already-verified backup if present on disk!
                stock_path = stock_backup
                reuse = False
                if os.path.isfile(stock_path) and os.path.getsize(stock_path) == target["stock_size"]:
                    self._q.put(("log", f"Checking existing stock backup: {stock_path}"))
                    h = core.hash_file(
                        stock_path,
                        progress_cb=lambda f, m: self._q.put(("prog", (0.2 * f, "Checking cached stock backup..."))),
                    )
                    if h["md5"] == target["stock_md5"] and h["sha256"] == target["stock_sha256"]:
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
                    if dl_info["md5"] != target["stock_md5"] or dl_info["sha256"] != target["stock_sha256"]:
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
            )
            # Also copy the matching WebGUI update .tar.gz alongside ChituUpgrade.bin if present
            web_name = target.get("webgui_update_file")
            if web_name:
                web_src = os.path.join(self._patches_dir, web_name)
                if os.path.isfile(web_src):
                    shutil.copy2(web_src, os.path.join(out_dir, web_name))
            # Write MD5SUMS next to ChituUpgrade.bin
            with open(os.path.join(out_dir, "MD5SUMS"), "w", encoding="utf-8") as mf:
                mf.write(f"{res['md5']}  ChituUpgrade.bin\n")
            return res

        def done(res):
            ok, data = res
            self._set_busy(False)
            if not ok:
                self.pbar["value"] = 0
                self.lbl_prog.configure(text="Failed")
                self._log(f"Build error: {data}")
                if not isinstance(data, InterruptedError):
                    messagebox.showerror(APP_TITLE, f"CFW build failed:\n\n{data}", parent=self)
                return

            self._built = data
            self.pbar["value"] = 100
            self.lbl_prog.configure(text="Build complete & verified")
            pw_hint = self._manifest.get("default_password_hint", "")
            self.lbl_out.configure(
                text=(
                    f"Verified CFW ready: {data['path']}\n"
                    f"Target: {data['label']}   Size: {data['size']:,} B   MD5: {data['md5']}"
                    + (f"\nInitial dashboard password: {pw_hint}" if pw_hint else "")
                ),
                style="Ok.TLabel",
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
            if sys.platform == "win32":
                self.cmb_usb["values"] = ["(No removable USB drives detected)"]
            else:
                self.cmb_usb["values"] = ["(USB auto-detect is Windows-only; use Save As)"]
            self.cmb_usb.current(0)
        else:
            self.cmb_usb["values"] = labels
            fat_idx = next((i for i, d in enumerate(self._usb_drives) if d["is_fat32"]), 0)
            self.cmb_usb.current(fat_idx)
        self._sync_action_buttons()

    def _on_write_usb(self) -> None:
        if not self._built or not self._usb_drives:
            return
        idx = self.cmb_usb.current()
        if idx < 0 or idx >= len(self._usb_drives):
            return
        drv = self._usb_drives[idx]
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
        self.pbar["value"] = 0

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
                self.pbar["value"] = 0
                self.lbl_prog.configure(text="USB verification failed")
                self._log(f"USB write/verify FAILED: {data}")
                messagebox.showerror(APP_TITLE, str(data), parent=self)
                return
            self.pbar["value"] = 100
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
        folder = os.path.dirname(self._built["path"])
        try:
            if sys.platform == "win32":
                os.startfile(folder)  # type: ignore[attr-defined]
            elif sys.platform == "darwin":
                subprocess.Popen(["open", folder])
            else:
                subprocess.Popen(["xdg-open", folder])
        except Exception as e:
            self._log(f"Could not open folder: {e}")


def main() -> None:
    enable_windows_dpi_awareness()
    pdir = sys.argv[1] if len(sys.argv) > 1 else None
    app = CFWBuilderApp(patches_dir=pdir)
    app.mainloop()


if __name__ == "__main__":
    main()

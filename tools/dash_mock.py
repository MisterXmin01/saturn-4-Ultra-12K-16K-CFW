#!/usr/bin/env python3
"""Mock printer for testing the dashboard page (mods/customer/mod/www/index.html) without a printer.

  python3 tools/dash_mock.py [--state idle|printing|finished|stopped] [--page PATH]

Serves, on 127.0.0.1 (standard library only):
  :3030  the page at /customer/mod/www/index.html (port 3030, so its redirect does not fire), a synthetic
         /tmp/sgweb/live.json (libsgtap's feed), directory listings in the app's own format (print files with a
         generated .goo header, sglog/resins with one profile), range requests, and /websocket = a minimal SDCP V3
         (Cmd 0 status, 1 attributes, 128 start, 129/131 pause/resume, 130 stop; other commands Ack 0).
  :8080  sgwebd.tcl's API: ping, session (logged in), login, logout, /api/cmd (finok, light, sound, heatmode, resin are acted on,
         every other command answers ok), /api/resin; other paths 404 / empty JSON.
Then e.g.:  chrome --headless --window-size=390,2400 --screenshot=out.png http://127.0.0.1:3030/customer/mod/www/index.html
Nothing here talks to a real printer.
"""
import argparse, base64, hashlib, json, os, re, socket, struct, threading, time, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GOO_SIZE = 195477 + 64


MACH = {"axis_params_Num": 2,
        "axis_params": [{"max_position": 230, "max_speed": 20, "distance_per_step": 0.000625, "stepper_direction": 1, "endstop_mode": 1,
                         "endstop_polarity_num": 2, "endstop_polarity": [0, 0], "home_direction": 1, "home_speed_num": 2, "home_speed": [5, 1],
                         "home_inverse_distance": 0, "home_return_distance": 5, "zero_position": 0, "zero_mode": 1, "accleration": 7, "v0": 0.05, "dt": 0.001},
                        {"max_position": 140, "max_speed": 900, "distance_per_step": 0.00703125, "stepper_direction": 1, "endstop_mode": 1,
                         "endstop_polarity_num": 2, "endstop_polarity": [0, 0], "home_direction": 1, "home_speed_num": 2, "home_speed": [36, 36],
                         "home_inverse_distance": 0, "home_return_distance": 60, "zero_position": 0, "zero_mode": 1, "accleration": 36, "v0": 36, "dt": 0.001}],
        "complete_lift_speed": 5, "complete_lift_distance": 80, "complete_ctrl_mode": 0, "manual_control_speed": 10,
        "mainboard_fan_pwm": 100, "uv_light_fan_pwm": 100, "beep_volume": 50, "standby_time": 300,
        "i_hold": 12, "i_run": 25, "i_change_interval": 1, "i_change_time": 1000, "acceleration": 36, "deceleration": 36,
        "rotate_param_Num": 1, "rotate_param": [{"before_n_layer_drop_speed1": 36, "after_n_layer_lift_speed1": 72, "printing_level_mode": 1,
                                                 "motor_sync_mode": 1, "layer_n_value": 50}],
        "manual_x_control_speed": 40, "manual_x_max_zero": -10, "rest_time_after_drop": 0, "temperature_max_limit": 70,
        "tank_temperature_target": 30, "sg_zero": 123456, "sg_leveing_ths": 4000, "sg_foregin_triger_ths": 5000, "z_i_hold": 9, "z_i_run": 18,
        "aic_enable": True, "first_starting": False, "before_n_layer_x_time_slow_mode": 8420, "after_n_layer_x_time_slow_mode": 4410,
        "temp_mode": 0, "agora_license": "secret", "EIOT_binded": 0}


def mach_bytes():
    """A fake machine_param_ref.bin: header without '{', compact JSON like the app's, 5 trailing bytes (some keys: the rest shows '–')."""
    return b"\x00\x01" + b"\x00" * 20 + json.dumps(MACH, separators=(",", ":")).encode() + b"\x00" * 5


def mach_set(spec, v):
    """the mock's /api/machine/set: spec = name | ax0.name | ax1.name | rp.name, optionally [i]"""
    import re
    m = re.match(r"^(?:(ax[01]|rp)\.)?([a-z][a-z0-9_]*)(?:\[(\d)\])?$", spec)
    if not m:
        raise ValueError("bad setting name " + spec)
    o = MACH if not m[1] else MACH["rotate_param"][0] if m[1] == "rp" else MACH["axis_params"][int(m[1][2])]
    if m[2] not in o:
        raise ValueError("setting %s is not exactly once in the saved file" % m[2])
    val = float(v) if "." in v else int(v)
    if m[3] is not None:
        o[m[2]][int(m[3])] = val
    elif isinstance(o[m[2]], bool):
        o[m[2]] = bool(val)
    else:
        o[m[2]] = val


def goo_bytes(lh=0.06, expo=2.5, bexpo=30.0, bcount=5, layers=1200):
    """a .goo V3 file: header only (+ padding), the fields the page reads at their offsets (tools/goo_info.py)"""
    b = bytearray(GOO_SIZE)
    b[0:4] = b"V3.0"
    b[4:12] = bytes.fromhex("07000000444c5000")
    struct.pack_into(">I", b, 195310, layers)
    struct.pack_into(">f", b, 195332, lh)
    struct.pack_into(">f", b, 195336, expo)
    struct.pack_into(">f", b, 195369, bexpo)
    struct.pack_into(">I", b, 195373, bcount)
    return bytes(b)


class State:
    def __init__(self, mode):
        self.lock = threading.Lock()
        self.mode = mode                              # idle printing finished stopped
        self.seq = 0
        self.cmd = {"id": "", "res": ""}
        self.hmode = 0
        self.resin = "Test Grey"
        self.tilt = [30, 90, 90, 90, 90, 0, 0, 144, 144, 144, 144, 0, 0]
        self.tcust = 1
        self.fin_pending = 0.0
        self.sw = {"light": 0, "sound": 1}
        now = time.time()
        self.files = {"/media/mmcblk0p3/": {"benchy_0.06mm.goo": (now - 3600, goo_bytes()),
                                            "cube_0.05mm.goo": (now - 7200, goo_bytes(lh=0.05, expo=2.2)),
                                            "old.ctb": (now - 86400, b"\0" * 2048)},
                      "/media/mmcblk0p1/": {"machine_param_ref.bin": (now - 9000, mach_bytes())},
                      "/media/mmcblk0p2/sglog/tiltprofiles/": {"Gentle.txt": (now - 900, b"n 30\nslow release 30 0 30\nslow return 60 0 60\nfast release 60 60 120\nfast return 90 0 90\n")},
                      "/media/mmcblk0p2/sglog/resins/": {"Test Grey.txt": (now - 600, b"bottom 6\ntransition 4\n20 25000 1500 0 0\n50 30000 2500 5000 3000\n100 40000 4000 0 0\n")}}

    def ui(self):
        if self.fin_pending and time.time() - self.fin_pending > 1.0:
            self.fin_pending = 0.0
            self.mode = "idle"
        st = {"finished": 9, "stopped": 8}.get(self.mode, 0)
        page = 10 if self.mode != "idle" else 3
        return {"ok": 1, "page": page, "st": st, "fin": int(st in (8, 9)), "pend": int(bool(self.fin_pending)),
                "note": "confirming" if self.fin_pending else "", **self.sw}

    def live(self):
        with self.lock:
            now = time.time()
            if self.rate <= 40:
                self.seq += 5
                r = [[self.seq - 4 + i, round(now - 1 + i * 0.2, 3), 120000 + (i * 37) % 50] for i in range(5)]
            else:                       # fast gauge: 20 slices [seq_last, t_last, mean, min, max, n] per 0.5 s, a peel-like bump
                per = self.rate // 40
                r = []
                for i in range(20):
                    self.seq += per
                    t = now - 0.5 + (i + 1) * 0.025
                    bump = 3000 * max(0.0, 1 - abs((t % 6) - 3))     # 30 g peak every 6 s
                    m = 120000 + bump
                    r.append([self.seq, round(t, 3), round(m), round(m - 80 - bump * 0.1), round(m + 80 + bump * 0.1), per])
            printing = self.mode == "printing"
            return {"v": 1, "now": now, "seq": self.seq, "have": 1, "frames": self.seq, "crc_bad": 0, "k": 100.33, "r": r,
                    "gs": {"rps": float(self.rate if self.rate > 40 else 10), "sd": 70.0, "age": 3, "set": self.rate if self.rate > 40 else 0, "ok": 1},
                    "ref": {"raw": 120000.0, "src": "tare", "t": int(now) - 60, "layer": -1},
                    "auto": {"on": 0, "note": ""},
                    "job": {"active": int(printing), "phase": "wait" if printing else "", "layer": 41 if printing else -1,
                            "csv": "", "file": "benchy_0.06mm.goo" if printing else "", "start": int(now - 900), "log": 1,
                            "jmax": [120000 + 1207200, 3, "drop"], "jmin": [120000 - 2159700, 1, "lift"]},
                    "cmd": dict(self.cmd), "alerts": [],
                    "heat": {"has_heater": 1, "t": 29.4, "sensor": 1, "ready": 1, "state": 2 if printing else 0, "on": int(printing),
                             "printing": int(self.mode != "idle"), "pre": 0, "hp": 1, "tpre": 30, "tprint": 30, "max": 60,
                             "mixg": 0, "mix": 0, "mixleft": 0, "mixn": 0, "mixlo": 6.0, "mixhi": 36.0, "zmove": 0, "zmsg": "",
                             "hmode": self.hmode, "hcont": int(printing and self.hmode > 0)},
                    "expo": {"job": int(printing), "mode": 1, "bon": 0, "b": -1, "non": 0, "n": -1, "fb": 30000, "fn": 2500,
                             "hb": 30000, "hn": 2500, "hok": 1, "bot": 5, "trans": 0, "total": 1200, "layer": 41,
                             "cf": 2500, "cs": 2800 if printing else -1, "inexp": 0, "runs": [],
                             "rp": {"name": self.resin, "n": 3, "err": 0, "th": 60 if printing else 0, "row": 1 if printing else -1,
                                    "how": 1 if printing else -1, "ib": 32000, "in": 2800, "nb": 6, "nt": 4, "ft": 0, "tz": 0, "tpre": 0, "tprint": 0, "um": [20, 50, 100],
                                    "cnt": [0, 0, 0], "miss": [[60, 36]] if printing else []}},
                    "wait": None, "tilt": {"n": self.tilt[0], "prof": self.tilt[1:] if self.tcust else [36, 36, 36, 36, 0, 0, 72, 72, 72, 72, 0, 0], "cv": self.tilt, "cust": self.tcust, "eff": self.tcust, "on": 1, "inst": 1, "pend": 0, "res": "applied"}, "zm": None, "wtest": None, "sys": None, "mach": {"ok": 1, "rl": 1, "v": {"i_hold": MACH["i_hold"], "i_run": MACH["i_run"]}}, "fan": None,
                    "flex": None, "spi": None, "mx": None, "layer": None, "disp": None, "ui": self.ui()}

    def sdcp_status(self):
        with self.lock:
            self.ui()
            cur = 0 if self.mode == "idle" else 1
            ps = {"printing": 3, "finished": 9, "stopped": 8}.get(self.mode, 0)
            return {"CurrentStatus": [cur], "PrintInfo": {"Status": ps, "CurrentLayer": 42 if cur else 0, "TotalLayer": 1200 if cur else 0,
                                                          "CurrentTicks": 900000, "TotalTicks": 3600000,
                                                          "Filename": "/local/benchy_0.06mm.goo" if cur else "", "TaskId": "mock"},
                    "TempOfUVLED": 31.0, "TempOfBox": 25.0, "TempTargetTank": 30, "TempOfTank": 29.4}


def listing(entries):
    rows = "".join(f'<tr><td><a href="{urllib.parse.quote(n)}">{n}</a></td><td name={int(t)}>x</td><td name={len(d)}>x</td></tr>'
                   for n, (t, d) in sorted(entries.items()))
    return f"<html><body><table>{rows}</table></body></html>".encode()


def make_handler(S, page_path, port):
    class H(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *a):
            pass

        def send(self, code, body, ctype="application/json", extra=None):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Headers", "Content-Type, X-SG-Token")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def do_OPTIONS(self):
            self.send(204, b"")

        # ---- :3030 ----
        def get_3030(self, path):
            if path == "/websocket" and self.headers.get("Upgrade", "").lower() == "websocket":
                return self.websocket()
            if path == "/customer/mod/www/index.html":
                return self.send(200, open(page_path, "rb").read(), "text/html; charset=utf-8")
            if path == "/tmp/sgweb/live.json":
                return self.send(200, json.dumps(S.live()).encode())
            d, _, name = path.rpartition("/")
            d += "/"
            if path.endswith("/") and path in S.files:
                return self.send(200, listing(S.files[path]), "text/html")
            if d in S.files and name in S.files[d]:
                data = S.files[d][name][1]
                rng = self.headers.get("Range", "")
                if rng.startswith("bytes="):
                    a, _, b = rng[6:].partition("-")
                    a, b = int(a or 0), min(int(b or len(data) - 1), len(data) - 1)
                    return self.send(206, data[a:b + 1], "application/octet-stream",
                                     {"Content-Range": f"bytes {a}-{b}/{len(data)}"})
                return self.send(200, data, "application/octet-stream")
            return self.send(404, b"not found", "text/plain")

        # ---- :8080 ----
        def api(self, method, path, body):
            if path == "/api/ping":
                return self.send(200, b"{}")
            if path == "/api/session":
                return self.send(200, b'{"in":true,"left":1800,"ttl":1800}')
            if path == "/api/login":
                return self.send(200, b'{"ok":true,"token":"mock","ttl":1800}')
            if method == "POST" and path == "/api/cmd":
                line = body.decode().strip()
                cid = f"{time.time():.6f}"
                res = "ok"
                with S.lock:
                    if line == "finok":
                        if S.mode in ("finished", "stopped"):
                            S.fin_pending = time.time()
                            res = "ok: confirming the finished screen"
                        else:
                            res = "error: no finished or stopped screen is shown"
                    elif line[:6] in ("light ", "sound "):
                        S.sw[line[:5]] = int(line[6])
                        res = f"ok: {line[:5]} {'on' if line[6] == '1' else 'off'}"
                    elif line.startswith("gaugerate "):
                        S.rate = int(line.split()[1]) or 10
                    elif line.startswith("heatmode "):
                        S.hmode = int(line.split()[1])
                    elif line.startswith("tilt ") and len(line.split()) == 14:
                        S.tilt = [int(x) for x in line.split()[1:]]
                    elif line.startswith("tiltmode "):
                        S.tcust = int(line.split()[1])
                    elif line.startswith("resin "):
                        S.resin = "" if line == "resin off" else line[6:]
                threading.Timer(0.3, lambda: S.cmd.update({"id": cid, "res": res})).start()
                return self.send(200, json.dumps({"id": cid}).encode())
            if method == "POST" and path == "/api/machine/set":
                lines = body.decode().split("\n")
                if any(l.startswith("auth:") and l != "auth:mock" for l in lines):
                    return self.send(403, b'{"error":"wrong password"}')
                crit = any(re.match(r"^(ax[01]|rp)\.|^(sg_zero|temperature_max_limit|acceleration|deceleration|manual_x_max_zero|first_starting)\b", l) for l in lines[1:])
                if crit and not any(l.startswith("auth:") for l in lines):
                    return self.send(403, b'{"error":"password required"}')
                n = 0
                try:
                    for l in lines[1:]:
                        if l and not l.startswith("auth:"):
                            k, v = l.split(" ")
                            mach_set(k, v)
                            n += 1
                except ValueError as e:
                    return self.send(400, json.dumps({"error": str(e)}).encode())
                S.files["/media/mmcblk0p1/"]["machine_param_ref.bin"] = (time.time(), mach_bytes())
                return self.send(200, json.dumps({"ok": True, "n": n, "backup": "20261209_120000_panel.bin", "crit": int(crit)}).encode())
            if method == "POST" and path == "/api/resin":
                name, _, text = body.decode().partition("\n")
                S.files["/media/mmcblk0p2/sglog/resins/"][name + ".txt"] = (time.time(), text.encode())
                return self.send(200, b'{"ok":true}')
            if method == "POST" and path == "/api/tiltprof":
                name, _, text = body.decode().partition("\n")
                S.files.setdefault("/media/mmcblk0p2/sglog/tiltprofiles/", {})[name + ".txt"] = (time.time(), text.encode())
                return self.send(200, b'{"ok":true}')
            if method == "POST" and path == "/api/tiltprofdel":
                S.files.setdefault("/media/mmcblk0p2/sglog/tiltprofiles/", {}).pop(body.decode().strip() + ".txt", None)
                return self.send(200, b'{"ok":true}')
            if method == "GET" and path == "/api/screen":         # a fake 800 x 480 landscape framebuffer (BGRA), double height
                w, h = 800, 480
                row = bytes(b for x in range(w) for b in (x * 255 // w, 60, 255 - x * 255 // w, 255))
                S.files.setdefault("/tmp/sgweb/", {})["screen.raw"] = (time.time(), row * (h * 2))
                return self.send(200, b'{"virtual_size":"800,960","bits_per_pixel":"32","stride":"3200","pan":"0,0",'
                                      b'"rotate":"","modes":"U:800x480p-60","file":"/tmp/sgweb/screen.raw"}')
            if method == "GET":
                return self.send(404, b'{"error":"not in the mock"}')
            return self.send(200, b'{"ok":true}')

        def do_GET(self):
            path = urllib.parse.unquote(urllib.parse.urlsplit(self.path).path)
            return self.get_3030(path) if port == 3030 else self.api("GET", path, b"")

        def do_POST(self):
            n = int(self.headers.get("Content-Length", 0) or 0)
            body = self.rfile.read(n) if n else b""
            path = urllib.parse.urlsplit(self.path).path
            return self.api("POST", path, body) if port == 8080 else self.send(404, b"")

        # ---- minimal websocket (text frames, client frames masked) ----
        def websocket(self):
            key = self.headers["Sec-WebSocket-Key"]
            acc = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
            self.send_response(101)
            self.send_header("Upgrade", "websocket")
            self.send_header("Connection", "Upgrade")
            self.send_header("Sec-WebSocket-Accept", acc)
            self.end_headers()
            self.close_connection = True
            sock = self.connection

            def send(obj):
                data = json.dumps(obj).encode()
                hdr = bytes([0x81]) + (bytes([len(data)]) if len(data) < 126 else bytes([126]) + struct.pack(">H", len(data)))
                sock.sendall(hdr + data)

            def recv_exact(n):
                buf = b""
                while len(buf) < n:
                    c = sock.recv(n - len(buf))
                    if not c:
                        raise ConnectionError
                    buf += c
                return buf
            try:
                while True:
                    h = recv_exact(2)
                    op, ln = h[0] & 0x0f, h[1] & 0x7f
                    if ln == 126:
                        ln = struct.unpack(">H", recv_exact(2))[0]
                    elif ln == 127:
                        ln = struct.unpack(">Q", recv_exact(8))[0]
                    mask = recv_exact(4) if h[1] & 0x80 else b"\0\0\0\0"
                    data = bytes(x ^ mask[i % 4] for i, x in enumerate(recv_exact(ln)))
                    if op == 8:
                        return
                    if op != 1:
                        continue
                    m = json.loads(data)
                    d = m.get("Data", {})
                    c, rid = d.get("Cmd"), d.get("RequestID")
                    with S.lock:
                        if c == 128:
                            S.mode = "printing"
                        elif c == 130:
                            S.mode = "stopped"
                    if c == 0:
                        send({"Status": S.sdcp_status(), "MainboardID": "mock", "Topic": "sdcp/status/mock"})
                    elif c == 1:
                        send({"Attributes": {"MachineName": "Mock Saturn 4 Ultra 16K", "MainboardID": "mock", "RemainingMemory": 5 << 30},
                              "MainboardID": "mock"})
                    send({"Id": "", "Data": {"Cmd": c, "Data": {"Ack": 0}, "RequestID": rid, "MainboardID": "mock"},
                          "MainboardID": "mock", "Topic": "sdcp/response/mock"})
            except (ConnectionError, OSError, ValueError):
                return
    return H


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--state", default="idle", choices=["idle", "printing", "finished", "stopped"])
    ap.add_argument("--rate", type=int, default=10, help="gauge readings per second to mimic (above 40: slices like a fast gauge)")
    ap.add_argument("--page", default=os.path.join(ROOT, "mods/customer/mod/www/index.html"))
    a = ap.parse_args()
    S = State(a.state)
    S.rate = a.rate
    for port in (3030, 8080):
        srv = ThreadingHTTPServer(("127.0.0.1", port), make_handler(S, a.page, port))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
    print(f"mock printer ({a.state}): http://127.0.0.1:3030/customer/mod/www/index.html  (helper :8080)", flush=True)
    while True:
        time.sleep(3600)


if __name__ == "__main__":
    main()

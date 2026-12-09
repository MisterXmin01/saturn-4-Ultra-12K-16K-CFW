#!/usr/bin/env python3
"""heat_noise.py - record the strain-gauge readings of an idle printer (read-only) and compare phases.

  python tools/analysis/heat_noise.py record <ip> <seconds> <out.jsonl> [label]
      polls http://<ip>:3030/tmp/sgweb/live.json once a second (the app's own read-only file server),
      keeps every new gauge reading (seq, time, raw) plus vat temperature, heater state and Z position.
  python tools/analysis/heat_noise.py report <file.jsonl> [...]
      per label: readings, mean, standard deviation, peak-to-peak, drift (least-squares slope),
      noise after removing the drift, all in grams (k from live.json), and heater on-time.
Nothing is written to the printer. Standard library only.
"""
import json
import math
import sys
import time
import urllib.request


def record(ip, secs, out, label="run"):
    url = f"http://{ip}:3030/tmp/sgweb/live.json"
    seen, t_end, n = set(), time.time() + float(secs), 0
    with open(out, "a", encoding="utf-8") as f:
        while time.time() < t_end:
            try:
                d = json.load(urllib.request.urlopen(url, timeout=3))
            except Exception as e:  # noqa: BLE001
                print("poll failed:", e, file=sys.stderr)
                time.sleep(1)
                continue
            h, zm = d.get("heat") or {}, d.get("zm") or {}
            for seq, ts, raw in d.get("r", []):
                if seq in seen:
                    continue
                seen.add(seq)
                n += 1
                f.write(json.dumps({"label": label, "seq": seq, "t": ts, "raw": raw, "k": d.get("k"),
                                    "vat": h.get("t"), "state": h.get("state"), "on": h.get("on"),
                                    "z": zm.get("now")}) + "\n")
            time.sleep(1)
    print(f"{label}: {n} readings -> {out}")


def stats(rows):
    k = rows[0]["k"] or 100.0
    g = [r["raw"] / k for r in rows]
    t = [r["t"] - rows[0]["t"] for r in rows]
    n = len(g)
    m = sum(g) / n
    sd = math.sqrt(sum((x - m) ** 2 for x in g) / n)
    mt = sum(t) / n
    stt = sum((x - mt) ** 2 for x in t) or 1.0
    slope = sum((t[i] - mt) * (g[i] - m) for i in range(n)) / stt
    res = [g[i] - (m + slope * (t[i] - mt)) for i in range(n)]
    sdr = math.sqrt(sum(x * x for x in res) / n)
    diffs = [g[i + 1] - g[i] for i in range(n - 1)]
    sdd = math.sqrt(sum(x * x for x in diffs) / len(diffs)) / math.sqrt(2) if diffs else 0
    on = sum(1 for r in rows if r.get("on")) / n
    zs = {r["z"] for r in rows if r.get("z") is not None}
    vats = [r["vat"] for r in rows if r.get("vat") is not None]
    return {"n": n, "secs": round(t[-1], 1), "mean_g": round(m, 1), "sd_g": round(sd, 2),
            "p2p_g": round(max(g) - min(g), 1), "drift_g_per_min": round(slope * 60, 2),
            "sd_detrended_g": round(sdr, 2), "sd_point_to_point_g": round(sdd, 2),
            "heater_on_frac": round(on, 2), "vat_c": (min(vats), max(vats)) if vats else None,
            "z_positions": sorted(zs)}


def report(files):
    rows = []
    for fn in files:
        rows += [json.loads(ln) for ln in open(fn, encoding="utf-8") if ln.strip()]
    by = {}
    for r in rows:
        by.setdefault(r["label"], []).append(r)
    for lab, rs in by.items():
        rs.sort(key=lambda r: r["seq"])
        print(lab, json.dumps(stats(rs)))
        on = [r for r in rs if r.get("on")]
        off = [r for r in rs if not r.get("on")]
        if on and off and len(on) > 20 and len(off) > 20:
            print("   heater pulse on ", json.dumps(stats(on)))
            print("   heater pulse off", json.dumps(stats(off)))


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) >= 4 and a[0] == "record":
        record(a[1], a[2], a[3], a[4] if len(a) > 4 else "run")
    elif len(a) >= 2 and a[0] == "report":
        report(a[1:])
    else:
        sys.exit(__doc__)

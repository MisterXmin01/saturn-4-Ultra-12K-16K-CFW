#!/usr/bin/env python3
"""goo_info.py - read an Elegoo .goo print file (format V3.0), standard library only.

  goo_info.py FILE                  header, first / last layer definitions, checks every layer's RLE checksum
  goo_info.py FILE --layers         one line per layer (z, exposure, waits, lift/retract, pwm, RLE bytes)
  goo_info.py FILE --png N OUT.pgm  decode layer N (0-based) to a grey PGM image (full panel resolution)

Layout: docs/refs/goo_format.txt (big-endian throughout; facts taken from UVtools' GooFile.cs, own code).
"""
import struct
import sys

MAGIC = bytes.fromhex("07000000444c5000")
HDR = [  # (name, struct code or ("s", n) / ("skip", n))
    ("Version", ("s", 4)), ("Magic", ("raw", 8)), ("SoftwareName", ("s", 32)), ("SoftwareVersion", ("s", 24)),
    ("FileCreateTime", ("s", 24)), ("MachineName", ("s", 32)), ("MachineType", ("s", 32)), ("ProfileName", ("s", 32)),
    ("AntiAliasingLevel", "H"), ("GreyLevel", "H"), ("BlurLevel", "H"),
    ("SmallPreview565", ("skip", 116 * 116 * 2 + 2)), ("BigPreview565", ("skip", 290 * 290 * 2 + 2)),
    ("LayerCount", "I"), ("ResolutionX", "H"), ("ResolutionY", "H"), ("MirrorX", "B"), ("MirrorY", "B"),
    ("DisplayWidth", "f"), ("DisplayHeight", "f"), ("MachineZ", "f"), ("LayerHeight", "f"), ("ExposureTime", "f"),
    ("DelayMode", "B"), ("LightOffDelay", "f"),
    ("BottomWaitTimeAfterCure", "f"), ("BottomWaitTimeAfterLift", "f"), ("BottomWaitTimeBeforeCure", "f"),
    ("WaitTimeAfterCure", "f"), ("WaitTimeAfterLift", "f"), ("WaitTimeBeforeCure", "f"),
    ("BottomExposureTime", "f"), ("BottomLayerCount", "I"),
    ("BottomLiftHeight", "f"), ("BottomLiftSpeed", "f"), ("LiftHeight", "f"), ("LiftSpeed", "f"),
    ("BottomRetractHeight", "f"), ("BottomRetractSpeed", "f"), ("RetractHeight", "f"), ("RetractSpeed", "f"),
    ("BottomLiftHeight2", "f"), ("BottomLiftSpeed2", "f"), ("LiftHeight2", "f"), ("LiftSpeed2", "f"),
    ("BottomRetractHeight2", "f"), ("BottomRetractSpeed2", "f"), ("RetractHeight2", "f"), ("RetractSpeed2", "f"),
    ("BottomLightPWM", "H"), ("LightPWM", "H"), ("PerLayerSettings", "B"), ("PrintTime", "I"),
    ("Volume", "f"), ("MaterialGrams", "f"), ("MaterialCost", "f"), ("PriceCurrencySymbol", ("s", 8)),
    ("LayerDefAddress", "I"), ("GrayScaleLevel", "B"), ("TransitionLayerCount", "H"),
]
LAYER = ">H15fH2sI"  # Pause, 15 floats, LightPWM, delimiter, DataLength
LAYER_F = ("PausePositionZ", "PositionZ", "ExposureTime", "LightOffDelay", "WaitTimeAfterCure", "WaitTimeAfterLift",
           "WaitTimeBeforeCure", "LiftHeight", "LiftSpeed", "LiftHeight2", "LiftSpeed2", "RetractHeight", "RetractSpeed",
           "RetractHeight2", "RetractSpeed2")


def read_header(f):
    h, off = {}, 0
    for name, t in HDR:
        if isinstance(t, tuple):
            kind, n = t
            raw = f.read(n)
            if kind == "s":
                h[name] = raw.split(b"\0")[0].decode("latin1")
            elif kind == "raw":
                h[name] = raw
        else:
            n = struct.calcsize(">" + t)
            h[name] = struct.unpack(">" + t, f.read(n))[0]
        off += n
    h["_size"] = off  # 195477 for V3.0
    return h


def layers(f, h):
    f.seek(h["LayerDefAddress"])
    sz = struct.calcsize(LAYER)
    for i in range(h["LayerCount"]):
        v = struct.unpack(LAYER, f.read(sz))
        d = {"Pause": v[0], **dict(zip(LAYER_F, v[1:16])), "LightPWM": v[16], "DataLength": v[18], "_pos": f.tell()}
        rle = f.read(d["DataLength"])
        f.read(2)  # "\r\n"
        yield i, d, rle


def rle_ok(rle):
    if len(rle) < 2 or rle[0] != 0x55:
        return False
    return rle[-1] == (~sum(rle[1:-1])) & 0xFF


def decode(rle, npix):
    out, color, i, last = bytearray(npix), 0, 1, len(rle) - 1
    pos = 0
    while i < last:
        b0 = rle[i]
        typ = b0 >> 6
        if typ == 2:  # difference chunk
            dt, dv = (b0 >> 4) & 3, b0 & 15
            color = (color + dv) & 0xFF if dt in (0, 1) else (color - dv) & 0xFF
            run = 1
            if dt in (1, 3):
                i += 1
                run = rle[i]
            i += 1
        else:
            if typ == 0:
                color = 0
            elif typ == 3:
                color = 0xFF
            else:  # 1: explicit grey byte follows
                i += 1
                color = rle[i]
            ln = (b0 >> 4) & 3
            run = b0 & 15
            for k in range(ln):  # high bytes, most significant first
                run += rle[i + 1 + k] << (4 + 8 * (ln - 1 - k))
            i += 1 + ln
        out[pos:pos + run] = bytes([color]) * run
        pos += run
    return out, pos


def main(a):
    if len(a) < 1:
        sys.exit(__doc__)
    with open(a[0], "rb") as f:
        h = read_header(f)
        if h["Magic"] != MAGIC:
            sys.exit("not a .goo file (magic %s)" % h["Magic"].hex())
        if "--png" in a:
            n, out = int(a[a.index("--png") + 1]), a[a.index("--png") + 2]
            for i, d, rle in layers(f, h):
                if i == n:
                    w, hh = h["ResolutionX"], h["ResolutionY"]
                    img, got = decode(rle, w * hh)
                    with open(out, "wb") as o:
                        o.write(b"P5\n%d %d\n255\n" % (w, hh))
                        o.write(img)
                    print("layer %d: %d of %d pixels decoded, rle %s -> %s" % (i, got, w * hh, "ok" if rle_ok(rle) else "BAD", out))
                    return
            sys.exit("no layer %d" % n)
        for k, v in h.items():
            if k != "Magic":
                print("%-26s %s" % (k, round(v, 4) if isinstance(v, float) else v))
        bad, first, last = 0, None, None
        for i, d, rle in layers(f, h):
            bad += not rle_ok(rle)
            first = first or d
            last = d
            if "--layers" in a:
                print("%5d z=%.3f exp=%.2f off=%.2f wac=%.2f wal=%.2f wbc=%.2f lift=%.2f@%.1f/%.2f@%.1f ret=%.2f@%.1f/%.2f@%.1f "
                      "pwm=%d pause=%d rle=%d" % (i, d["PositionZ"], d["ExposureTime"], d["LightOffDelay"], d["WaitTimeAfterCure"],
                                                  d["WaitTimeAfterLift"], d["WaitTimeBeforeCure"], d["LiftHeight"], d["LiftSpeed"],
                                                  d["LiftHeight2"], d["LiftSpeed2"], d["RetractHeight"], d["RetractSpeed"],
                                                  d["RetractHeight2"], d["RetractSpeed2"], d["LightPWM"], d["Pause"], d["DataLength"]))
        tail = f.read(11)
        print("first layer   ", {k: round(v, 3) if isinstance(v, float) else v for k, v in first.items()})
        print("last layer    ", {k: round(v, 3) if isinstance(v, float) else v for k, v in last.items()})
        print("RLE checksums  %d bad of %d" % (bad, h["LayerCount"]))
        print("footer magic   %s" % ("ok" if tail[3:] == MAGIC else "BAD " + tail.hex()))


if __name__ == "__main__":
    main(sys.argv[1:])

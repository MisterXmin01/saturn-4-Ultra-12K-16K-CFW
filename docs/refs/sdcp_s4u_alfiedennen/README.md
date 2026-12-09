# SDCP V3 on the Elegoo Saturn 4 Ultra 16K — real-device notes (firmware V1.5.6)

Real-device observations of how a **resin** Elegoo Saturn 4 Ultra 16K behaves over
[SDCP V3](https://github.com/cbd-tech/SDCP-Smart-Device-Control-Protocol-V3.0.0), and
where it **diverges from the published spec**. The excellent
[WalkerFrederick/sdcp-centauri-carbon](https://github.com/WalkerFrederick/sdcp-centauri-carbon)
documents the *FDM* Centauri Carbon; this is a resin sibling for the Saturn 4 Ultra.

Every claim below is a direct observation against a live machine unless marked *(community-known)*.
Corrections and additions welcome via issues/PRs.

- **Device:** Elegoo Saturn 4 Ultra 16K · firmware **V1.5.6** · tilting-vat MSLA · onboard WiFi
- **Method:** direct SDCP probes — UDP discovery + WebSocket command/response capture — against the live printer

---

## Transport

| Surface | Endpoint | Notes |
|---|---|---|
| Discovery | UDP broadcast `M99999` → port **3000** | JSON blob with `Data.Attributes` + `Data.Status` |
| Control | WebSocket `ws://<ip>:3030/websocket` | request/response + `status`/`attributes` pushes |
| Upload | HTTP chunked `POST http://<ip>:3030/uploadFile/upload` | 1 MB chunks; **~170 KB/s** over onboard WiFi (a 66 MB `.goo` ≈ 7 min) |
| Camera | `rtsp://<ip>:554/video` | single-client in practice; `MaximumVideoStreamAllowed = 2` |

Request envelope: `{Id, Data:{Cmd, Data, RequestID(hex16), MainboardID, TimeStamp, From}, Topic:"sdcp/request/<MainboardID>"}`.
Command **responses** arrive on `sdcp/response/<id>`; rich state arrives as separate pushes on
`sdcp/status/<id>` (`Status` key) and `sdcp/attributes/<id>` (`Attributes` key) — the Cmd 1 reply itself
carries no attributes, the push does.

---

## Command support — verified on this device

Legend: ✅ works · ⛔ **no response at all** (not an `Ack` — silence) · ⚠️ works, with a real-device caveat.

| Cmd | Name | Status | Real-device notes |
|----:|------|:------:|-------------------|
| 0 | RequestStatus | ✅ | rich state on `sdcp/status/<id>` push |
| 1 | RequestAttributes | ✅ | rich data on `sdcp/attributes/<id>` push (not the response) |
| 128 | StartPrint | ⚠️ | `{Filename, StartLayer:0}` → `{Ack:0}`. **Returns `Ack:1` (BUSY) if fired too soon after upload — see quirk [E].** |
| 129 / 130 / 131 | Pause / Stop / Continue | ✅ | standard `{Ack:0}` |
| 132 | StopMaterialFeeding | ⛔ | **no response** — FDM concept, not implemented on resin |
| 133 | SkipPreheating | ⛔ | **no response** — despite resin having a real preheat hold (see quirks), the command is silent |
| 258 | RetrieveFileList | ✅ | `{Url:"/local"\|"/usb"}` → `{Ack, FileList:[{name:"/local/x.goo", type}]}`; **`type 1`=file, `0`=folder**. Works mid-print (read-only) |
| 259 | BatchDeleteFiles | ⚠️ | `{FileList:[...], FolderList:[]}` → `{Ack:0}`, file removed. **A non-existent path also returns `Ack:0`** (lenient; no `ErrData`) — don't infer "deleted" from `Ack:0` alone |
| 260 | RetrieveFileInfo | ⛔ | **no response** — so there is **no file-size** available over SDCP on this machine |
| 320 | RetrieveHistory | ✅ | `{Ack, HistoryData:[taskId,...]}` |
| 321 | RetrieveTaskDetails | ✅ | wraps detail in `HistoryDetailList[0]`; includes `TimeLapseVideoUrl`, thumbnails |
| 386 | SetVideoStream | ⚠️ | `{Enable:1}` → `{Ack, VideoUrl}`. **Returns `Ack:1` when over-cap — for BOTH `Enable:0` and `Enable:1`** (you can't disable/clear leaked sessions in software; see [camera-stream-leak.md](camera-stream-leak.md)) |
| 387 | SetTimelapse | ✅ | `{Enable:0/1}`. **Must be enabled BEFORE Cmd 128** — the Saturn won't backfill a timelapse after layer 0 |

> **Spec divergence to flag:** the cbd-tech spec documents 132/133 as returning a normal `Ack:0`. On this
> resin firmware they return **nothing at all**. 260 is tagged Centauri-Carbon-only in danielcherubini's
> `const.py`; it is also silent on resin.

---

## Behavioural quirks

### [E] Post-upload `Ack:1` (BUSY) race — presence in the file list is NOT "ready to start"
Sending `Cmd 128` immediately after an upload is rejected with `Ack:1` (BUSY) **even after the file already
appears in the `Cmd 258` list.** Verifying-landed via 258 is not sufficient. A **~15 s settle after upload**
(or, more correctly, waiting for `CurrentStatus` to return to idle / out of the `FILE_TRANSFERRING` state)
then re-issuing `Cmd 128` returns `Ack:0`. No client appears to handle this; a BUSY-aware retry/settle is
the robust pattern.

### Preheat hold — firmware parks at layer 0 until the vat heater reaches target
On start, `CurrentStatus` goes active but `CurrentLayer` stays **0** for minutes while the built-in vat
heater warms, then it begins exposing. Observed: parked at `0/1113` for ~3 min, then `0 → 1 → 2 → 3…`.
This is normal — not a stall — so "layer 0 for a while after start" is expected on a cold vat.

### [F] Camera start-window hold-off
Pulling the RTSP feed during the first few layers — while the printer initialises its per-layer timelapse
capture — wedges the single-client stream. Gating the host `ffmpeg` until `CurrentLayer >= 3` lets **live
view and timelapse coexist** (finer-grained than the usual power-cycle / on-demand-snapshot mitigations).

### Video-stream counter leaks past the cap
A client killed without sending RTSP `TEARDOWN` (e.g. `SIGKILL`) leaves its session in the printer's table;
`NumberOfVideoStreamConnected` climbs (**seen 3→4→5**) and never recovers, and `Cmd 386` can't clear it —
**power-cycle only.** Full mechanism + fix: **[camera-stream-leak.md](camera-stream-leak.md)**.

### Tilting-vat behaviour *(community-known; confirmed on-device)*
- `LiftHeight` / `LiftSpeed` / `RetractSpeed` in the `.goo` are **ignored** by firmware — documented by
  [UVtools](https://github.com/sn4k3/UVtools) via `HaveTiltingVat`; the machine behaves accordingly.
- **Fast vs Normal** mode is a **touchscreen-only** toggle — no SDCP command, no `.goo` flag (~5.5 s/layer Fast vs ~8 s Normal).
- Peel force scales with peel-**line length**, not layer area.

---

## Attributes of note (`Cmd 1`)

`NumberOfVideoStreamConnected` / `MaximumVideoStreamAllowed` (2), `ReleaseFilm` / `ReleaseFilmMax`
(release-film wear cycle counter), `DevicesStatus` (per-subsystem: UV-LED temp sensor, LCD, strain gauge,
Z motor, tilt/rotate motor, tank, release film), `ResolutionX/Y` (15120×6230), build volume
(218.88 × 128.88 × 220 mm), supported file types (`CTB, GOO`), firmware version.

## Not settable over SDCP on this device (UI / touchscreen only)
Timelapse capture positions (`TLPStartCapPos` / `TLPNoCapPos` / `TLPInterLayers` — read-only; only 387
on/off), release-film counter reset, WiFi/network config, Z-offset / bed level / self-test. There is **no
file download** over SDCP (upload only); the timelapse video is fetched over HTTP via `TimeLapseVideoUrl`
from `Cmd 321`.

---

## References
- Official spec: [cbd-tech/SDCP-Smart-Device-Control-Protocol-V3.0.0](https://github.com/cbd-tech/SDCP-Smart-Device-Control-Protocol-V3.0.0)
- FDM sibling capture (format model): [WalkerFrederick/sdcp-centauri-carbon](https://github.com/WalkerFrederick/sdcp-centauri-carbon)
- Broadest client / Home Assistant integration: [danielcherubini/elegoo-homeassistant](https://github.com/danielcherubini/elegoo-homeassistant)
- `.goo` handling / tilting-vat truth: [sn4k3/UVtools](https://github.com/sn4k3/UVtools)

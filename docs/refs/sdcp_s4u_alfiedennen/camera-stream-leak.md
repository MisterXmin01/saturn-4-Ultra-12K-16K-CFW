# Camera video-stream counter leak — mechanism and fix

On the Elegoo Saturn 4 Ultra 16K (firmware V1.5.6), the printer's live RTSP session counter
(`NumberOfVideoStreamConnected`) can climb past its cap (`MaximumVideoStreamAllowed`, **2** on this
machine) and never recover — after which the live feed wedges and only a **power-cycle** fixes it. This
note explains why, and how to prevent it from a client/host.

## Mechanism

- The printer counts live RTSP sessions in `NumberOfVideoStreamConnected`, capped at `MaximumVideoStreamAllowed`.
- A **clean** client disconnect sends an RTSP `TEARDOWN`, and the printer decrements the counter.
- If the client process is **hard-killed (`SIGKILL`) or crashes**, it never sends `TEARDOWN`. The printer
  keeps that session in its table indefinitely — the counter is **not** decremented.
- This **accumulates across restarts**: observed `NumberOfVideoStreamConnected` climbing **3 → 4 → 5** over
  a few days of process restarts, never recovering on its own.
- Once over the cap, new stream attempts wedge (a fresh `ffmpeg` gets `Invalid data found when processing
  input` / 0 frames), and `Cmd 386 {Enable:1}` returns `Ack:1` ("exceeded maximum simultaneous streaming limit").

## You can't clear it in software

Probing `Cmd 386` directly, idle, at 5/2 over-cap:

```
count @ start        : (5, 2)
386 {Enable:0} -> resp : {"Ack": 1}   # disable is ALSO refused over-cap
count after Enable=0 : (5, 2)          # counter does not move
386 {Enable:1} -> resp : {"Ack": 1}
count after Enable=1 : (5, 2)
```

A `Cmd 386 {Enable:0}` ("disable the stream") does **not** release leaked sessions once over the cap — it
is refused with `Ack:1` just like enable, and the counter doesn't move. As far as we can tell, **only a
printer power-cycle clears the leaked sessions.**

## Fix (client / host side)

1. **Terminate the RTSP client with `SIGTERM`, not `SIGKILL`**, and wait briefly for it to exit. `ffmpeg`'s
   RTSP demuxer sends `TEARDOWN` on `SIGTERM`, so the printer releases the slot cleanly. `SIGKILL` orphans
   the session — that's the leak.
2. **Ensure a supervisor never `SIGKILL`s the process before that teardown runs.** A common trigger: a
   long-lived MJPEG response holds the server's graceful shutdown past the supervisor's stop-timeout, the
   supervisor escalates to `SIGKILL`, and *that* orphans `ffmpeg`. Fix with (a) an explicit shutdown handler
   that tears the stream client down, and (b) bounding the server's graceful-shutdown window so it always
   completes well within the supervisor timeout. Net effect: the process is never hard-killed, so the RTSP
   client always gets to send `TEARDOWN`.
3. **Gate capture on machine state, and hold off during the first few layers.** Pulling RTSP during the
   print's start window (while the printer initialises its per-layer timelapse capture) wedges the
   single-client stream; hold the client off until `CurrentLayer >= 3` so live view and timelapse coexist.

## Verified data (Saturn 4 Ultra 16K, fw V1.5.6)

- `MaximumVideoStreamAllowed` = 2 (firmware-fixed; no command raises it).
- `Cmd 386 {Enable:0}` and `{Enable:1}` both return `Ack:1` when over-cap; counter unaffected.
- Concurrent / rapid `ffmpeg` reconnects → `Invalid data found when processing input`, 0 frames (single-client RTSP).
- Recovery from a leaked/wedged state: printer power-cycle only.

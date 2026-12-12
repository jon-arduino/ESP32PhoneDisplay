# Link health and out-of-range behaviour — plan

Status: agreed design, not yet implemented. Covers ESP32PhoneDisplay (ESP library), ESP32WebDisplay, and the RemoteGFX iPhone app.

## 1. Goal

When the user walks out of range for a few seconds (target case: about 6 s) and comes back:

- the phone shows "Connection lost" and stops sending touch;
- the sketch can pause (games) or just have its drawing discarded (UI);
- on return the screen redraws and the UI resumes **without restarting the program or the session**;
- behaviour and numbers are the same on BLE, WiFi and Web.

Constraint: existing sketches assume they are talking to a real display. Without opting in, they must behave exactly as they do today.

## 2. Principles

1. **Two layers.**
   - *Baseline*: the transport's own dead-link detection and reconnect. Always on, invisible to sketches.
   - *Link monitor*: opt-in module (pings, `linkHealthy()`, `onLinkLost`, `onLinkRestored`, frame discard, phone overlay). Off by default.
   A bug in the monitor must never break baseline reconnect.
2. **Never continue a stream after a partial frame.** Drop whole frames only (every frame is a single `send()`), or drop the connection.
3. **Redraw on resume.** The phone's picture can differ from the sketch's model after discarded frames; the existing redraw path repairs it.
4. **Ping/pong is protocol, not a WiFi feature.** In the end only the monitor uses it; the WiFi transport's built-in ping is retired last.
5. **Each stage ships on its own**, defaults to off, and can be the last one.

## 3. Baseline (no pings) — target state

| Case | Detector |
|---|---|
| ESP sending, phone vanished | AsyncTCP ack timeout (default 5 s) closes the connection |
| ESP idle, phone vanished | `AsyncClient::setKeepAlive(ms, count)` (exists in AsyncTCP 3.3.8) |
| Phone idle, ESP vanished or rebooted | NWProtocolTCP keepalive (`enableKeepalive`, `keepaliveIdle/Interval/Count`); a rebooted ESP answers the next packet with a TCP reset |
| Phone leaves WiFi | Network.framework path/viability update (often 1–2 s) |
| BLE | Link-layer supervision timeout (currently 2 s); phone must auto-reconnect (stage 1) |
| Web | `ws.onclose`; keepalive as for WiFi on the ESP side |

Backward compatibility: a new phone app must still answer pings from older ESP libraries, and must only apply its ping-timeout logic after it has actually seen a ping.

## 4. Link monitor design

### 4.1 Protocol
- New ESP→phone frame `GFX_CMD_LINK_MONITOR`: `enable u8, pingMs u16 LE, lostMs u16 LE`. Proposed opcode **0x73** (next free after TOUCH_DELAY 0x72; confirm in GraphicsProtocol.h).
- enable=1: phone starts watching inbound silence with the given thresholds, shows the overlay, gates touch. enable=0: stops.
- No ack. The ESP learns the link is alive from pongs and any other inbound bytes.
- Old phone apps skip unknown opcodes and still answer pings, so the ESP side works without the overlay.
- Existing `GFX_CMD_PING` 0xF0 / `BC_CMD_PONG` 0xF1 are reused.

### 4.2 States and defaults
| State | Trigger | ESP | Phone |
|---|---|---|---|
| OK | traffic arriving | normal | normal |
| PAUSED | no inbound byte for `lostMs` (default 2500 ms) | discard drawing frames at frame boundary, never block | overlay, no touch sent, pending output cleared |
| DEAD | baseline detector fires (WiFi/Web: keepalive/ack timeout; BLE: supervision) | connection dropped, reconnect | reconnect |

- Default ping 1000 ms. Any inbound byte counts as proof of life.
- Hysteresis: two good frames to leave PAUSED; overlay shown for a minimum time to avoid flicker.
- Thresholds must exceed the phone's worst redraw time (slow bitmap redraws have been observed to delay pongs).
- Recovery: phone sends touch-up, then the existing redraw request; sketch's `onRedrawRequest` repaints.

### 4.3 ESP API
```
linkMonitor.enable(pingMs = 1000, lostMs = 2500);
linkMonitor.disable();
bool linkMonitor.linkHealthy();
linkMonitor.onLinkLost(cb);  linkMonitor.onLinkRestored(cb);
```
- Class is transport-independent. Transports provide two hooks: "inbound byte arrived" (one line in the back-channel parser) and "discard frame?" (one check at the top of `send()`).
- Callback context: callbacks must not run inside a transport's background task if sketches draw in them. Either dispatch from the sketch's own context or document "set a flag, don't draw". Decision needed in stage 2.
- The monitor's ping replaces the transport's built-in ping while enabled (no double pings).

### 4.4 Phone and Web
- Phone: silence detector and overlay live in `DisplayPipeline` (uniform for WiFi and BLE); `BackChannelSender.sendTouch` drops touch while PAUSED.
- BLE: `BLEManager` re-issues `central.connect()` on an unexpected disconnect (no timeout, completes when the ESP returns), with a `userRequestedDisconnect` flag; `isReconnecting` published so `BluetoothScanView` does not start scanning and `LiveGraphicsView` can show the overlay.
- Web page: same silence detector and overlay in JavaScript.

## 5. Stages

Each stage lists deliverable, tests, and exit criteria.

### Stage 0 — Test harness (ESP)
- Debug "blackhole" switch: for N seconds discard all inbound and outbound bytes without closing anything. Transport-independent.
- **Tests:** blackhole 6 s and 20 s on each transport; confirm nothing else changes with the switch off.
- **Exit:** repeatable outage simulation on all three transports.
- Note: the blackhole simulates an application-level silence only. It exercises the monitor, not TCP/BLE baseline detection.

### Stage 1 — BLE auto-reconnect (phone, baseline, standalone)
- `BLEManager` re-connect on unexpected disconnect; `isReconnecting`; `BluetoothScanView` stays on the live view and does not scan during reconnect; reset retry state on user disconnect.
- **Tests:** power-cycle ESP; walk out and back (>2 s, <30 s); user taps Disconnect (must not reconnect); Bluetooth toggled off/on; app backgrounded during outage.
- **Exit:** after any outage the display returns and the sketch redraws with no manual action.
- Also check the suspected BLE bug: `xStreamBufferReset` in `onDisconnect` can fail if a task is blocked on the buffer (sketch blocked in `send()` with `portMAX_DELAY`). Verify with a forced disconnect during a large bitmap.

### Stage 2 — Link monitor, log-only (ESP)
- Opcode, `LinkMonitor` class, parser hook; enabled only by an explicit call; state changes printed to Serial; no discard, no callbacks, no phone changes.
- Develop on **WiFi first** (where stall/blocking behaviour lives), then attach to BLE and Web.
- **Tests:** blackhole 6 s / 20 s per transport; log shows OK→PAUSED at about `lostMs`, PAUSED→OK on recovery, no flapping; phone busy with a slow redraw does not cause false PAUSED.
- **Exit:** thresholds chosen from measured data; callback-context decision made.

### Stage 3 — Phone overlay and touch gating
- Handle `LINK_MONITOR`; silence detector in `DisplayPipeline`; "Connection lost" overlay in `LiveGraphicsView`; touch gating; touch-up plus redraw request on recovery; clear pending output on loss.
- **Tests:** blackhole 6 s: overlay appears, touch ignored, overlay clears, screen redraws; mid-stroke touch paint across an outage leaves no stuck finger; older ESP library (no LINK_MONITOR) unchanged.
- **Exit:** identical UI behaviour on WiFi and BLE.

### Stage 4 — Frame discard and callbacks (ESP)
- Discard-at-`send()` while PAUSED; `onLinkLost` / `onLinkRestored`; `linkHealthy()`.
- **Tests:** 6 s blackhole while the sketch draws continuously (no blocking, no connection drop, no partial frames, no `[GFXBuf] resync`); 20 s blackhole falls through to DEAD and reconnects; game sketch pauses via `linkHealthy()`; UI sketch needs no code change beyond its existing redraw handler.
- **Exit:** 6 s outage is seamless on all three transports; 20 s outage reconnects cleanly.

### Stage 5 — Web
- Web transport hooks; page silence detector and overlay; ESP-side keepalive for the websocket.
- **Tests:** as stages 3 and 4 in a browser; tab hidden/visible; laptop sleep.

### Stage 6 — Baseline hardening and ping retirement
- ESP: `setKeepAlive` on accepted clients (WiFi and Web). Phone: TCP keepalive options on `NWConnection`; ping-timeout logic only after a ping has been seen.
- **Tests (real world, not blackhole):** phone WiFi switched off for 30 s; ESP power-cycled while the phone is idle; ESP power-cycled while the phone is touching; confirm detection and reconnect times are acceptable.
- **Then** remove the WiFi transport's built-in ping/pong timeout; the monitor is the only user of 0xF0/0xF1.
- **Exit:** no regression in reconnect behaviour with old and new app/library combinations.

### Stage 7 — Optional: BLE supervision timeout
- Raise to about 6 s so BLE can ride out a short outage in place. Verify what iOS accepts (believed ~2–6 s per Apple's accessory guidelines — unverified).
- **Test:** 6 s walk-out stays connected and recovers via PAUSED; a longer one reconnects via stage 1.

## 6. Test matrix (run after stages 1, 4, 5, 6)

| Scenario | BLE | WiFi | Web |
|---|---|---|---|
| ESP power-cycled, phone idle | | | |
| ESP power-cycled, phone touching | | | |
| Walk out 6 s, back | | | |
| Walk out 20 s, back | | | |
| Blackhole 6 s (monitor on) | | | |
| Blackhole 20 s (monitor on) | | | |
| User disconnects (no auto-reconnect) | | | |
| App backgrounded and foregrounded | | | |
| Old sketch (monitor off) unchanged | | | |
| Old app + new library; new app + old library | | | |

Pass criteria for every row: no `[GFXBuf] resync` lines, no stuck finger, no restart of the sketch, screen correct after recovery.

## 7. Risks

- State-machine bugs (hysteresis, thresholds) — mitigated by log-only stage and blackhole tests.
- Callback thread context — decide before stage 4.
- Library-dependent baseline (AsyncTCP keepalive/ack timeout, iOS TCP behaviour) — verified only by stage 6 real-world tests.
- False PAUSED from slow phone redraws — thresholds from measured data.
- Cannot build Swift here: phone stages need on-device testing.

## 8. Open questions

- Confirm opcode 0x73 is free in all three codebases.
- Callback dispatch context.
- Whether iOS accepts a ~6 s BLE supervision timeout.
- Default `lostMs` (2500 ms proposed) after stage 2 measurements.

## 9. Progress and decisions (updated 2026-11-30)

- **Stage 1 (BLE auto-reconnect) — done and tested on device.** `BLEManager` re-issues `central.connect()` on an unexpected disconnect (no retry loop; a CoreBluetooth connect never times out); `isReconnecting` keeps `BluetoothScanView` on the live view. Verified: ESP restart, manual disconnect/reconnect, 50 ft walk, Bluetooth switched off and on.
- **Finding:** iOS does not reliably deliver `didDisconnectPeripheral` when Bluetooth is switched off. `BLEManager` now treats power-off as a lost link itself, drops its state, and on power-on re-acquires the peripheral with `retrievePeripherals(withIdentifiers:)`.
- **Stage 0 (blackhole) — built, on hold.** Reworked as a *stall* (hold and deliver later), not a frame drop, because a real outage loses nothing: buffers fill, then drain in order. Real outages (shielding, radio toggles) are used for now; software control comes later. Lowering ESP TX power is not a useful substitute (minimum is not zero, link becomes lopsided).
- **Resume vs redraw — decision: the ESP is always master (2026-11-23).** An earlier design had the phone keep its image and tell the ESP "resumed" via an extra byte on `DISPLAY_AVAILABLE`. Dropped: the phone is a display, not a coprocessor, and it cannot vouch for its own state after a gap. Contract instead: (1) on every (re)connect the phone resets to a blank display with touch off; (2) the library only supplies connect/disconnect/display-available events, stores nothing; (3) the *app* keeps its own model of the picture and repaints it. Touch-on is the handshake: the phone ignores touch until the ESP sends TOUCH_BEGIN, so the sketch sends it LAST (BEGIN -> UI -> replay -> flush -> TOUCH_BEGIN).
- **BLE_TouchPaint3 — built and tested on device.** Keeps a 4000-dot ring buffer, single `paintAll()` routine, triggered by `onDisplayAvailable(true)`. Verified over repeated forced drops: strokes restored each time, CLR respected. Test aid `BleTransport::dropLink(holdOffMs)` (ESP-side disconnect, optional advertising hold-off) with console keys d/D/L and the PRG button. Note: the "N dots restored in M ms" print measures queueing only (the stream buffer absorbs ~8 KB), not on-air time.
- **WiFi — done and tested (2026-11-25).** `WiFiTransport::dropLink(holdOffMs)` (accept-and-close hold-off; stopping/restarting the AsyncServer is unsafe because lwIP bind fails with ERR_USE while the old connection is in TIME_WAIT); `WiFi_TouchPaint3`. **Finding:** WiFi modem sleep (the default) delayed inbound pongs/touch by 100-300 ms and caused `[Ping] Late` and laggy drawing. Now: modem sleep only while no phone/browser is connected, radio awake while connected; `setPowerSave(bool)` (false = always awake) and `setPowerSaveWhileConnected(bool)`.
- **Web — updated and tested (2026-11-26).** `WebTransport::dropLink`, dead-link drop after 9 s with no inbound byte, drop the connection (not just a frame) when a send stalls 10 s or `binary()` fails, same idle-only power save, `Web_TouchPaint3`, stats line now opt-in (`setStatsInterval(ms)`). Tested: forced drops (d, D), tab/app switching, laptop lid closed ~15 s (dropped at 9 s, recovered). The page already retried with backoff and sent availability + redraw on open.
- **Frame size limit — decision (2026-11-26).** `GFX_MAX_FRAME_BYTES` = 4096 including header, enforced centrally in `ESP32PhoneDisplay`; oversize frames are dropped with a warning; `WiFiTransport::send()` and `WebTransport::send()` refuse frames larger than their buffers instead of stalling. Bitmaps are already cut into ~2 KB strips; text is one frame per character; titles limited to 128 chars. Docs (protocol.md, transport.md, bitmap-protocol.md, web.md) corrected: the old text described a WiFi ring buffer and an 8 KB limit. Delivered as zips; to be built and committed by the owner.
- **Review of ESP32WebDisplay (external, 2026-11-26) — triage.** Acted on: failed `binary()` loses a batch (now drops the connection); frame-size consistency (page accepts 32 KB). To do: pixel-exact test silently skipped in `run_tests.sh` unless the reference is built; LICENSE placeholder grants no rights (pick a permissive licence for both repos); legacy bitmap payload validation test; shared protocol spec and capability negotiation (later); custom fonts / UTF-8 (issues #5, #6).
- **Open:** (a) one-time BLE failure to reconnect after being out of range (unreproduced; advertising watchdog available); (b) web page shows placeholder T1/T2 buttons by default, the iPhone shows none until a sketch defines them (issue text drafted, not yet filed: GitHub access not available from this session); (c) `run_example` transport selection (needs `run_example2`); (d) WiFi password committed in BandwidthTest.ino to remove/rotate.
- **Next:** commit the WiFi, Web and frame-limit zips; then stage 2 (log-only LinkMonitor, WiFi first) and the rest of stages 2-7; Blackhole remains on hold.

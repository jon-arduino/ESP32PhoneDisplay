# Link protocol 1.1 — acked stream, replay and resume (plan)

Status: design notes only (2026-12-07, updated 2026-12-11). **Next sprint**, after the multi-display work (`MultiDisplayPlan.md`). Nothing here is built. Link protocol 1.0 is what ships today and stays the default.

## 1. Goal

When a display disconnects and comes back (BLE blip, WiFi roam, browser reload of the socket, phone backgrounded), it picks up where it left off instead of going blank and being fully repainted. The ESP knows exactly what the display has rendered, so it replays only what was missed. A full repaint remains the fallback.

## 2. Compatibility rules

1. Link protocol 1.0 (today) is untouched. A 1.1 ESP talks 1.0 to a 1.0 display and the other way round; 1.1 features are used only when both ends declare them.
2. The level is found with the **protocol-level query** built in multi-display stage 2: the display replies with major.minor and a capability bit set; 1.1 adds the capability "acked stream / resume".
3. Sketches need no change. `onDisplayAvailable(true)` keeps its meaning for the sketch: "this display is blank or stale, repaint". With 1.1 it fires only when resume is not possible.

## 3. Design

### 3.1 Acked ping/pong
- `PING(offset)`: `offset` is a 32-bit count of stream bytes (frame headers included) sent so far, taken at a frame boundary. The display replies `PONG(offset)` after it has **rendered** everything before that point. Because the stream is ordered, one echo acknowledges everything up to `offset`. It also still gives liveness and round-trip time. Several pings may be in flight.
- When: after about 1 KB of data at the next frame boundary, and at least every 1 s when idle (about 8 bytes per KB). No pong for about 3 s = suspect, about 9 s = drop (ties into LinkHealthPlan).
- Offsets use wrap-safe arithmetic (32-bit wraps after days at BLE speed).
- A 1.0 display gets today's payload-less ping.

### 3.2 Ack window = flow control
The ESP never sends more than a window (about 4 KB, at most the smallest transport buffer) past the last ack. A display that renders slowly slows the sketch end to end. In `MultiTransport`, "progress" for the stall rule becomes "the ack advanced". This replaces the free-space query (`txSpace()`) as the main signal; `txSpace()` stays as a lower-level guard.

### 3.3 Replay log
- A ring of recent frames with their offsets, **above** the transports (transport buffers are cleared on disconnect, so they cannot be the log). Size configurable (start 16 KB); the Heltec V3 has no PSRAM.
- Every frame is recorded even when no display is connected.
- Entries older than the last ack of every connected display, and older than the latest `display.begin()` (BEGIN resets the display), are dropped. The fillScreen-skip shortcut is not safe because drawing state (text size, rotation, cursor) carries over, so a display is always replayed exactly from its offset, or repainted.
- A display whose offset has fallen out of the ring is marked "needs repaint".

### 3.4 Resume handshake
- On connect the display sends `HELLO`: session id, applied offset (end of the last complete frame it rendered, not the last pong it sent), protocol level.
- The ESP compares: same session id and offset still in the log: send `STREAM_START(session, offset)` and replay from there; the display checks the offset matches. Otherwise: new session id, `onDisplayAvailable(true)`, normal repaint.
- Session id = random number chosen by the ESP at boot (and when the log is invalidated). The ESP rebooting, the app being restarted, or a different phone all fall back to a repaint.
- Because session and offsets belong to the ESP's stream, a phone can move from BLE to WiFi (or the browser) and resume without a repaint. This does what `DualTransport` attempted.
- Touch and keys are not replayed. On reconnect the display sends a touch-up if a finger was down.

### 3.5 Multi-display
One shared log, one position per display. Slowest connected display sets the window; a disconnected display never holds the sketch up (its position simply falls out of the ring if it is away too long). A display that joins mid-stream has no history and gets a repaint, which is broadcast as today; resume removes most repaint flashes because a reconnecting display no longer needs one.

### 3.6 Option to consider: connection slots and a shared output ring
Status: an option for this sprint, not a decision. Raised 2026-12-11 while discussing what really limits the number of displays.

**Idea.** Today `MultiTransport` wraps whole transports, and each transport has its own send buffer (BLE about 8 KB, WiFi about 4 KB, Web about 24 KB, oversized now that frames are capped at 4 KB) and, in the web library, a single client. Instead, keep a pool of up to 4 **connection slots**, each able to hold one client of any type. BLE, TCP and WebSocket become listeners that claim a free slot when a client connects.

**Why it fits 1.1.** The 3.3 replay log is already a shared ring. If the ring is the only output buffer, each slot needs just a read position into it, which is the per-display position of 3.5. The slowest slot throttles the writer, and a slot that makes no ack progress is dropped, as in 3.2.

**Per slot (small):**
- link handle: BLE connection, TCP socket or WebSocket client id
- back-channel parser (16 bytes today), version/caps/protocol level, ack and read positions
- input-owner state (non-owner input is discarded, never buffered, so no shared input buffer is needed)
- stall timer

**What it would give:**
- Output memory is one ring (for example 16 KB) whatever the number of displays, instead of a buffer per transport. These are estimates; they need measuring on the Heltec V3.
- "Two browsers at once" and "two phones on WiFi" follow from the shared limit of 4 instead of one per transport.
- Any mix of BLE, WiFi phone and browser.

**What it does not fix:**
- Airtime. Every display gets its own copy of the stream on the air, and BLE and WiFi share one radio. This is probably the binding limit, not RAM.
- Per-connection memory inside AsyncTCP, the web server and the BLE stack.
- The ring must still be large enough for the busiest draw (open question in section 6).

**Migration, if chosen:**
1. Keep the sketch-facing API unchanged (`ESP32PhoneDisplay(multi)`, `RemoteTouchScreen(multi)` and all callbacks), so existing single-transport and `MultiTransport` sketches keep working.
2. Add the slot pool inside `MultiTransport`, with the existing transports as the first listeners; no transport rewrite needed at first.
3. Move transport send buffers to the shared ring as part of 1.1b/1.1d.
4. Let the web library and `WiFiTransport` accept more than one client each, claiming slots.

**Decision point:** after 1.1a (acked ping/pong) and the ring size measurements. If airtime or the ring size makes more than two displays impractical, the extra generality is not worth the work.

## 4. Changes needed outside the ESP library
- **Web page:** keep the canvas across socket reconnects (it already does), report applied offset, answer `PING(offset)`. Prototype here first: we own both ends and have e2e tests.
- **iPhone app:** keep the canvas across disconnects (it blanks on connect by design today), session id, applied offset, `HELLO`, `PONG`.
- **`TftSink`:** acks immediately, needs no resume.

## 5. Stages (proposed)
1. **1.1a** Acked ping/pong with offset, round-trip stats, ack window; no replay. Web page first, then app.
2. **1.1b** Replay log and resume on the ESP; web page first.
3. **1.1c** iPhone app resume.
4. **1.1d** Per-display positions in `MultiTransport`, stall rule based on ack progress. (The connection-slot option in 3.6 would be decided here.)

Tests: disconnect and reconnect mid-stroke (picture continues, no repaint), idle for longer than the log covers (repaint), app killed and restarted (repaint), ESP reboot (repaint), BLE to WiFi hop, two displays with one dropping, 1.0 app against 1.1 ESP unchanged.

## 6. Open questions
- Log size and cost on the Heltec V3 (a busy bitmap draw overflows 16 KB in under a second).
- Optional rolling checksum in the pong to detect drift.
- How much of LinkHealthPlan stages 2–4 (round-trip stats, overlay, frame discard) is replaced by this.
- Whether the ack window lets us remove blocking `send()` timeouts in the transports.
- Whether to adopt the connection-slot pool (3.6), and if so when.

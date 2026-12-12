# Link protocol 1.1 — resilient link: acked stream, buffer, resume

Status: design, rewritten 2026-12-12. Next sprint, after the multi-display work (`MultiDisplayPlan.md`). Nothing here is built. Link protocol 1.0 ships today and stays the default.

## 1. Goal

A link that survives short outages (phone sleeps, steps out of range, BLE blip, WiFi roam) **without an app repaint**. The ESP knows what each display has rendered, keeps the frames it missed, and sends only those on reconnect.

Fallback, always available: if resume is not possible (display joined late, was away too long, buffer overflowed, ESP rebooted), the app is signalled with `onDisplayAvailable(true)` and repaints. Apps must handle that signal; the transport only reduces how often it happens.

Not a goal: session ids, or treating a phone that moves from BLE to WiFi as a "rejoin". A different transport is a new display and gets a repaint.

## 2. Rules

1. Link 1.0 is untouched. 1.1 features are used only when both ends declare the capability bit (version query already exists).
2. Sketches need no change. Callbacks keep their meaning; `onDisplayAvailable(true)` now fires only when resume is not possible.
3. Opt-in size: `transport.enableReplay(bytes)`. Off = today's behaviour and no extra RAM.

## 3. Design

**3.1 Acked ping/pong.** `PING(offset)`: offset is a u32 count of stream bytes sent so far (wrap-safe), taken at a frame boundary. The display answers `PONG(offset)` once it has *rendered* everything before it. One echo acks all earlier bytes, and still gives liveness and round-trip time. Sent about every 1 KB of data and at least every 1 s when idle. No pong for about 3 s = suspect, about 9 s = drop (LinkHealthPlan thresholds). The stream offset starts at a random value at each ESP boot, so the offset itself identifies the stream and no session id is needed.

**3.2 Ack window = flow control.** Never send more than a window (about 4 KB) past the last ack. A slow display slows the sketch. In `MultiTransport`, "progress" for the stall rule means "the ack advanced". `txSpace()` stays as a low-level guard.

**3.3 Shared log.** One ring of recent frames and offsets, above the transports. Each display has one read position. A frame is kept until every connected display has acked it, and then only as long as a recently disconnected display could still resume from it. The ring is fixed size; when a display's position falls out of it, that display is marked "needs repaint". Transport send buffers shrink to the ack window (the web transport's 24 KB buffer goes away; unacked frames live in the log).

**3.4 Resume.** On connect the display sends `HELLO(applied offset, level)`, where applied offset = end of the last complete frame it rendered. If the offset is still in the log, the ESP sends `STREAM_START(offset)` and replays from there. Otherwise `onDisplayAvailable(true)`. A fresh display sends "none" and gets a repaint. Touch and keys are not replayed; the display sends a touch-up if a finger was down.

**3.5 Trim at clear (optional, later).** Frames before the last full-screen clear (`fillScreen`, a full-canvas `fillRect`, `begin()`) are not needed. Keep a small snapshot of drawing state (text size, cursor, colours, rotation, title, buttons, touch mode) taken at each clear. Then a display resumes from "snapshot + frames since clear" even if its own offset was before the clear, and a late join gets this too while the log is valid. Dashboards never clear, so for them this changes nothing; they rely on the log window or the app repaint.

**3.6 Multi-display.** One log, one position per display. The slowest connected display sets the window; a disconnected display never holds the sketch up. Repaint requests are **targeted**: frames the app sends during the repaint for a joining display go only to that display, so the others do not flash.

**3.7 Resources (fonts, sprites, bitmaps).** Not built now. Reserve opcodes and capability bits. The app re-sends them in its repaint routine until a resource table with a manifest exists (with issues #5 and #6).

## 4. Outside the ESP library
- **Web page:** keeps its canvas across reconnects (already does), reports applied offset, answers `PING(offset)`. Prototype here first (we own both ends and have e2e tests).
- **iPhone app:** keep the canvas across disconnects (it blanks on connect today), applied offset, `HELLO`, `PONG`.
- **`TftSink`:** not needed; the real TFT never disconnects.

## 5. Stages
1. **1.1a** Acked ping/pong, ack window, stall rule on ack progress, smaller web buffer. No replay. Web page first, then app.
2. **1.1b** Log and resume on the ESP, web page first.
3. **1.1c** iPhone app resume.
4. **1.1d** Per-display positions and targeted repaint in `MultiTransport`.
5. **1.1e** (optional) Trim at clear with settings snapshot.

Tests: drop and reconnect mid-stroke (no repaint); away longer than the log covers (repaint); app killed (repaint); ESP reboot (repaint); two displays with one dropping (the other carries on, no flash); late join (targeted repaint); 1.0 app against 1.1 ESP unchanged.

## 6. Open questions
- Log size on the Heltec V3 (no PSRAM; a busy bitmap draw can overflow 16 KB in under a second). Measure first.
- How long a disconnected display's position is held.
- Optional rolling checksum in the pong to detect drift.
- Which of LinkHealthPlan stages 2–4 this replaces.
- More than one browser (up to 10) and the connection-slot pool: separate discussion, to follow this review.

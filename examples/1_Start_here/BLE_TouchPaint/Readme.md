# BLE_TouchPaint

Finger painting over BLE. Draw on the iPhone screen with your finger,
tap colour swatches to change colour, tap CLEAR to erase.

This is the simpler paint example — one touch point processed per loop pass,
one flush per dot. For a version that draws every point of a fast stroke, see **BLE_TouchPaint3**.

## What this example demonstrates

- **Touch, as simply as possible** — `ts.getPoint()` returns the newest position, one point is
  drawn per loop pass.
- **Colour swatches and a CLEAR button** hit-tested in the sketch.

Connection handling is the minimum: after a reconnect it draws the screen and switches touch on
again, but the painting is gone, because the sketch does not keep it. See **BLE_TouchPaint3** for
a paint sketch that brings the painting back.

## Hardware required

- Any ESP32 board
- No additional hardware — the iPhone is the display and touchscreen

## How to run

1. Flash to your ESP32
2. Open RemoteGFX → **Bluetooth** → connect
3. Draw on the screen with your finger
4. Tap a colour swatch at the top to change colour
5. Tap **CLEAR** to erase the canvas

## Keeping it responsive

- Draw only when the finger has moved. `getPoint()` reports a resting finger on every pass, and
  sending the same dot again and again fills the link, so drawing falls behind.
- Call `flush()` after drawing, so the phone shows it at once.

Because `getPoint()` returns only the newest position, a fast stroke can leave gaps between dots.
`BLE_TouchPaint3` draws every queued point, then flushes once. See it and
[docs/porting.md](../../../docs/porting.md) for the technique.

## Porting from Adafruit_GFX

All drawing calls are identical. Lines that differ are marked `// #Ported:`
in the source. See [docs/porting.md](../../../docs/porting.md) for the full
porting guide.

## See also

- `BLE_TouchPaint3` — drains the touch queue, and survives a lost connection
- `BLE_TouchButtons` — on-screen buttons with touch hit detection
- [docs/transport.md](../../../docs/transport.md) — connection callbacks and
  display availability explained
- [docs/porting.md](../../../docs/porting.md) — touch queue draining,
  connection interval, flush() explained
# BLE_TouchPaint

Finger painting over BLE. Draw on the iPhone screen with your finger,
tap colour swatches to change colour, tap CLEAR to erase.

This is the simpler paint example — one touch point processed per loop pass,
one flush per stroke. For a low-latency version that stays right under your
finger at any drawing speed, see **BLE_TouchPaint3**.

## What this example demonstrates

- **Touch, as simply as possible** — `ts.getPoint()` returns the newest position, one point is
  drawn per loop pass.
- **Colour swatches and a CLEAR button** hit-tested in the sketch.

It has no connection handling: it draws its screen once, when the first phone connects. After a
reconnect the app is blank and this sketch does not redraw it, so reset the board. See
**BLE_TouchPaint3** for a paint sketch that survives a lost connection.

## Hardware required

- Any ESP32 board
- No additional hardware — the iPhone is the display and touchscreen

## How to run

1. Flash to your ESP32
2. Open RemoteGFX → **Bluetooth** → connect
3. Draw on the screen with your finger
4. Tap a colour swatch at the top to change colour
5. Tap **CLEAR** to erase the canvas

## Why strokes lag at high drawing speed

`BLE_TouchPaint` calls `ts.getPoint()` once per loop pass and draws one
point. At a 15ms BLE connection interval this limits throughput to ~67
strokes/sec. Fast finger movement generates more than that — lag accumulates.

`BLE_TouchPaint3` solves this by draining the full touch queue each loop pass
and flushing once after all points are drawn. See that example and
[docs/porting.md](../../../docs/porting.md) for a full explanation of the
technique and why it makes such a dramatic difference.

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
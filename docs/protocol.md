# ESP32PhoneDisplay Wire Protocol

This document describes the binary protocol between the ESP32 and the iPhone
app. It is intended for anyone building an alternative receiver (Android,
desktop, web, etc.) or a custom transport implementation.

## Overview

Two independent byte streams share the same physical link (BLE or WiFi):

```
ESP32 → iPhone    GFX stream      Drawing commands + touch control
iPhone → ESP32    Back-channel    Touch events, keys, pong
```

Both streams use the same frame format. They never collide — the ESP32 only
sends GFX frames, the iPhone only sends back-channel frames (except PONG,
which is a back-channel reply to a GFX PING).

## Frame format (both directions)

```
[0xA5]       magic byte — always 0xA5
[lenLo]      payload length, uint16 little-endian, low byte
[lenHi]      payload length, uint16 little-endian, high byte
             length = 1 (cmd byte) + sizeof(payload)
[cmd]        command opcode
[payload...] 0 or more bytes, command-specific
```

Total frame size = 4 + payload_length bytes.

All multi-byte integers are **little-endian** throughout — frame headers,
payload fields, coordinates, colors, everything.

Colors are **RGB565** uint16 little-endian.

---

## GFX stream (ESP32 → iPhone)

### System commands

| Cmd  | Name            | Payload                        | Notes                          |
|------|-----------------|--------------------------------|--------------------------------|
| 0x01 | BEGIN           | w(2) h(2)                      | Set virtual display size       |
| 0x02 | FILL_SCREEN     | color(2)                       | Clear to color                 |
| 0x03 | FLUSH           | none                           | Explicit frame boundary (see below) |
| 0x05 | SET_ROTATION    | r(1)                           | 0-3, same as Adafruit_GFX     |
| 0x06 | INVERT_DISPLAY  | invert(1)                      | 0=normal, 1=inverted           |
| 0x07 | CLOSE_DISPLAY   | none                           | End the session and clear the screen |
| 0x08 | SET_TITLE       | UTF-8 text, no terminator      | Title bar text |
| 0x09 | CLEAR_BUTTONS   | none                           | Remove the toolbar buttons |
| 0x0A | ADD_BUTTON      | keyCode(1) labelLen(1) label   | Add or update a toolbar button. The library cuts labels to 8 bytes |
| 0x0B | VERSION_QUERY   | none                           | Asks the display for its link protocol and features (see below) |
| 0x0C | READ_CHECKSUM   | id(1) x(2) y(2) w(2) h(2)      | Asks for a CRC-32 of a rectangle of pixels (see Pixel readback) |
| 0x0D | READ_PIXELS     | id(1) x(2) y(2) w(2) h(2)      | Asks for the pixels of a rectangle (see Pixel readback) |

### FLUSH behavior

`FLUSH (0x03)` marks an explicit frame boundary. It is **not required for
rendering** — the iPhone app auto-flushes when it detects a gap in the
command stream. However, sending FLUSH at the end of each logical frame is
strongly recommended:

- Makes frame boundaries explicit and deterministic
- Prevents partial frames from rendering mid-draw during complex scenes
- Ensures the display updates promptly rather than waiting for the auto-flush
  timeout
- Makes your code easier to reason about

**Best practice:**
```cpp
display.fillScreen(BLACK);
display.drawCircle(120, 160, 50, GREEN);
display.setCursor(10, 10);
display.print("Hello");
display.flush();   // render everything above as one atomic frame
```

Without `flush()`, the app will still render — but timing is less
predictable, especially over BLE where packet pacing varies.

### Drawing commands

| Cmd  | Name            | Payload                                       |
|------|-----------------|-----------------------------------------------|
| 0x10 | DRAW_PIXEL      | x(2) y(2) color(2)                            |
| 0x11 | DRAW_LINE       | x0(2) y0(2) x1(2) y1(2) color(2)             |
| 0x12 | DRAW_FAST_HLINE | x(2) y(2) w(2) color(2)                       |
| 0x13 | DRAW_FAST_VLINE | x(2) y(2) h(2) color(2)                       |
| 0x20 | DRAW_RECT       | x(2) y(2) w(2) h(2) color(2)                  |
| 0x21 | FILL_RECT       | x(2) y(2) w(2) h(2) color(2)                  |
| 0x22 | DRAW_ROUNDRECT  | x(2) y(2) w(2) h(2) r(2) color(2)             |
| 0x23 | FILL_ROUNDRECT  | x(2) y(2) w(2) h(2) r(2) color(2)             |
| 0x30 | DRAW_CIRCLE     | x(2) y(2) r(2) color(2)                       |
| 0x31 | FILL_CIRCLE     | x(2) y(2) r(2) color(2)                       |
| 0x32 | DRAW_TRIANGLE   | x0(2) y0(2) x1(2) y1(2) x2(2) y2(2) color(2) |
| 0x33 | FILL_TRIANGLE   | x0(2) y0(2) x1(2) y1(2) x2(2) y2(2) color(2) |

### Bitmap commands

| Cmd  | Name           | Payload                                  |
|------|----------------|------------------------------------------|
| 0x40 | DRAW_BITMAP    | x(2) y(2) w(2) h(2) + bitmap bytes      |
| 0x41 | DRAW_BITMAP_BG | x(2) y(2) w(2) h(2) fg(2) bg(2) + bitmap bytes |

0x42 to 0x45 (a colour of its own, RGB565, masked and gray bitmaps) are in
[bitmap-protocol.md](bitmap-protocol.md).

For 0x40 and 0x41, bitmap data is 1-bit monochrome, row-major, MSB first — same format as
Adafruit_GFX `drawBitmap()`. Byte count = ceil(w × h / 8).

### Text commands

| Cmd  | Name              | Payload       |
|------|-------------------|---------------|
| 0x50 | SET_CURSOR        | x(2) y(2)    |
| 0x51 | SET_TEXT_COLOR    | color(2)      |
| 0x52 | SET_TEXT_COLOR_BG | fg(2) bg(2)  |
| 0x53 | SET_TEXT_SIZE     | size(1)       |
| 0x54 | SET_TEXT_WRAP     | wrap(1)       |
| 0x55 | CP437             | enable(1)     |
| 0x56 | SET_FONT          | fontId(2)     |
| 0x57 | WRITE_CHAR        | c(1)          |
| 0x5A | FONT_DEFINE       | slot(1) fingerprint(4) first(2) last(2) yAdvance(1) glyphCount(2) bitmapBytes(4) |
| 0x5B | FONT_CHUNK        | slot(1) offset(4) data(n), n <= 1024 |
| 0x5C | FONT_QUERY        | id(1) count(1) then count x [slot(1) fingerprint(4)], count <= 8 |

#### Fonts (0x56, 0x5A, 0x5B, 0x5C)

`setFont(font)` sends the GFXfont to the displays the first time it is used on a connection, then
selects it. Nothing is built into the displays.

- **FONT_DEFINE** starts a font in `slot` (1..8). Its data is `glyphCount` glyph records of 7 bytes
  (bitmapOffset u16 LE, width, height, xAdvance, xOffset i8, yOffset i8) followed by `bitmapBytes`
  of glyph bitmaps, exactly as in the GFXfont (glyphCount = last - first + 1).
- **FONT_CHUNK** carries that data in pieces; `offset` counts from the first glyph record.
- `fingerprint` is the CRC-32 (IEEE, as zlib) of first (u16 LE), last (u16 LE), yAdvance (u8), the
  glyph records and the glyph bitmaps, i.e. of the 5 header bytes followed by the whole font data.
  It names the font. A display checks it when the last byte arrives and uses the font only when
  every byte has arrived and the fingerprint matches.
- **FONT_QUERY** (displays with `GFX_CAP_FONT_CACHE`): such a display keeps every font it receives,
  by fingerprint, across connections and app launches. For each item it looks the fingerprint up:
  if it keeps that font, it puts the font in `slot` as if FONT_DEFINE had sent it; if not, it empties
  the slot. It does this in order with the drawing commands, but answers `FONT_HAVE` (0xE6) at once,
  with bit k set when it keeps item k. Displays without a cache ignore the command.
- The library asks before it sends: the first time a font is needed on a connection, `setFont()`
  sends FONT_QUERY for every font in its slots whose state is unknown on this connection (one
  question covers them all after a reconnect) and waits for every connected display that may
  answer. A display that answered the version query without `GFX_CAP_FONT_CACHE` is not waited for.
  Only fonts some display lacks are sent. A display that does not answer within
  `setFontAskTimeout()` (default 1000 ms) is not asked again until the next reconnect, and fonts
  are sent as without a cache. Transports with no back channel (`replySources()` is 0) send fonts
  without asking.
- **SET_FONT** `fontId`: 0 = built-in 5x7 font, 1..8 = slot. Bit 15 set = select without moving the
  cursor; without it, the display moves the cursor as Adafruit_GFX::setFont() does (down 6 pixels from
  the built-in font to a GFXfont, up 6 going back). A slot the display does not have draws with the
  built-in font.
- Text in a GFXfont follows Adafruit_GFX::write()/drawChar(): the cursor is the baseline, newline adds
  yAdvance x size, wrap when x + size x (xOffset + width) > screen width, the background colour is not
  drawn, characters outside first..last are skipped.
- After the transport's `linkEpoch()` changes (a display connected or joined) the library asks (or
  sends) again. Displays empty their slots when they reset on a new connection; a display with a
  font cache keeps the fonts themselves.

### Touch control commands

These tell the iPhone to start, stop, or reconfigure touch reporting. The
iPhone sends nothing until it receives TOUCH_BEGIN.

| Cmd  | Name         | Payload                  | Notes                          |
|------|--------------|--------------------------|--------------------------------|
| 0x70 | TOUCH_BEGIN  | mode(1) interval_ms(2)  | Start touch, set mode+throttle |
| 0x71 | TOUCH_END    | none                     | Stop touch reporting           |
| 0x72 | TOUCH_DELAY  | interval_ms(2)           | Update move throttle           |

**TOUCH_BEGIN payload:**
- `mode` (1 byte):
  - `0x00` — single touch: emulates both resistive (`Adafruit_TouchScreen`)
    and capacitive single-touch displays (`Adafruit_FT6206`, `Adafruit_CST816`).
    Sketch code using `getPoint()` and `p.z > MINPRESSURE` works unchanged.
  - `0x01` — single touch with gestures: swipe, double-tap, long-press *(future)*
  - `0x02` — multi-touch: up to 5 simultaneous points, different API *(future)*
- `interval_ms` (2 bytes, little-endian): milliseconds between TOUCH_MOVE
  events. `0` = every event, `50` = 50ms (20Hz default), `100` = 10Hz.

**TOUCH_DELAY payload:**
- `interval_ms` (2 bytes, little-endian): new throttle while touch is active.

### Transport commands

| Cmd  | Name | Payload | Notes                              |
|------|------|---------|------------------------------------|
| 0xF0 | PING | none    | WiFi and web heartbeat — the display replies with PONG |

---

## Back-channel (iPhone → ESP32)

### Transport

| Cmd  | Name | Payload | Notes                    |
|------|------|---------|--------------------------|
| 0xF1 | PONG | none    | Reply to GFX PING (WiFi) |

### Display state

| Cmd  | Name              | Payload      | Notes |
|------|-------------------|--------------|-------|
| 0xE0 | REDRAW_REQUEST    | none         | The app came back to the foreground: draw again |
| 0xE1 | DISPLAY_AVAILABLE | available(1) | 1 = ready to draw, 0 = not visible |

### Version reply

| Cmd  | Name    | Payload | Notes |
|------|---------|---------|-------|
| 0xE3 | VERSION | major(1) minor(1) reserved(2, zero) caps(4, little-endian) | Answer to VERSION_QUERY |

### Pixel readback

Answers to `READ_CHECKSUM` (0x0C) and `READ_PIXELS` (0x0D). A display that has them sets
`GFX_CAP_READBACK` (bit 8) in its `VERSION` answer.

| Cmd  | Name           | Payload | Notes |
|------|----------------|---------|-------|
| 0xE4 | PIXEL_CHECKSUM | id(1) status(1) crc(4) | Answer to READ_CHECKSUM |
| 0xE5 | PIXEL_DATA     | id(1) status(1) offset(4) then up to 240 pixels (2 bytes each) | Answer to READ_PIXELS, in as many frames as needed |

- The display answers after it has drawn every command that came before the request, so the
  answer shows exactly what the ESP drew up to that point.
- Pixels come from the display's picture at the size given to BEGIN, in the current rotation,
  before any scaling to the phone's screen: pixel (x, y) is the sketch's pixel (x, y).
- The rectangle (x, y signed) may run off the screen; pixels outside it read as 0, as
  `GFXcanvas16::getPixel()` does. Pixels are RGB565 little-endian, row-major over the rectangle.
  After `invertDisplay(true)` they are the inverted colours that are shown.
- `crc` is CRC-32 (zlib: reflected polynomial 0xEDB88320, start 0xFFFFFFFF, final inversion)
  of those pixels as bytes, low byte first. `ESP32PhoneDisplay::pixelChecksum()` computes the same.
- `offset` is the index of the frame's first pixel in the rectangle. Frames come in order; the
  last one ends at w*h. At most 240 pixels per frame keeps every back-channel frame under 512
  bytes, the ESP parser's buffer. Over BLE the app splits a frame into writes the link accepts.
- `id` is copied from the request, so a late answer to an old request is ignored.
- `status`: 0 = ok, 1 = no picture yet (no BEGIN), 2 = empty rectangle or more than 1,048,576
  pixels. On an error, one frame with no pixels (`crc` and `offset` 0).

### Font cache reply

| Cmd  | Name      | Payload | Notes |
|------|-----------|---------|-------|
| 0xE6 | FONT_HAVE | id(1) have(1) | Answer to FONT_QUERY: id echoed, bit k = the display keeps item k's font and has put it in that slot |

### Key commands

| Cmd  | Name | Payload | Notes           |
|------|------|---------|-----------------|
| 0xF2 | KEY1 | none    | Toolbar button 1 |
| 0xF3 | KEY2 | none    | Toolbar button 2 |

### Touch events

Sent by the iPhone when touch is active (after TOUCH_BEGIN received).

| Cmd  | Name        | Payload          | Notes                      |
|------|-------------|------------------|----------------------------|
| 0x10 | TOUCH_DOWN  | x(2) y(2) z(1)  | Finger placed on screen    |
| 0x11 | TOUCH_MOVE  | x(2) y(2) z(1)  | Finger moved (throttled)   |
| 0x12 | TOUCH_UP    | none             | Finger lifted              |

**Touch payload:**
- `x`, `y` (2 bytes each, little-endian): virtual display coordinates,
  clamped to `[0, width-1]` × `[0, height-1]`. Origin (0,0) is top-left.
  Touches in the letterbox/pillarbox border are dropped and never sent.
- `z` (1 byte): contact pressure. Always `128` on DOWN/MOVE, `0` on UP.
  iPhone capacitive screens have no real pressure — 128 is chosen to be
  above any `MINPRESSURE` threshold used in Adafruit_TouchScreen sketches
  (typically 10–100).

---

## Link protocol level and capabilities

**Link protocol 1.0** is the protocol described in this document. Version 1.1 (acked stream, replay and resume) is planned and not yet defined.

When a display becomes available, `MultiTransport` sends `VERSION_QUERY` (0x0B) to it, before the sketch's repaint. The display answers `VERSION` (0xE3) with its protocol major.minor and a 32-bit capability set:

| Bit | Constant | Meaning |
|-----|----------|---------|
| 0 | `GFX_CAP_BITMAP_1BIT` | 1-bit bitmaps (0x40-0x42) |
| 1 | `GFX_CAP_BITMAP_RGB`  | RGB565, masked and gray bitmaps (0x43-0x45) |
| 2 | `GFX_CAP_TOUCH`       | touch |
| 3 | `GFX_CAP_KEYS`        | toolbar buttons / keys |
| 4 | `GFX_CAP_TITLE`       | title |
| 5 | `GFX_CAP_FONTS`       | GFXfonts sent by the ESP (0x56, 0x5A, 0x5B) |
| 6 | `GFX_CAP_UTF8`        | UTF-8 text (not supported yet) |
| 7 | `GFX_CAP_ACKED_STREAM`| link protocol 1.1 acked stream and resume |
| 8 | `GFX_CAP_READBACK`    | pixel readback: READ_CHECKSUM and READ_PIXELS (0x0C, 0x0D) |
| 9 | `GFX_CAP_FONT_CACHE`  | keeps sent fonts by fingerprint, answers FONT_QUERY (0x5C) with FONT_HAVE (0xE6) |

Unused bits are zero, and receivers ignore bits they do not know. A display that does not answer is a 1.0 device with unknown features: nothing is restricted and frames are sent as before. Displays must ignore commands they do not know, so the query is harmless to older apps and pages. With several displays, `MultiTransport::caps()` is the set every answering display has, and `protocolLevel()` is the lowest level. `ESP32PhoneDisplay` skips commands a display set has declared it cannot show (one warning per feature). Today that covers bitmaps, `setFont`, title, buttons and touch control.

## Coordinate system

- Origin (0,0) is **top-left**
- Positive x goes **right**, positive y goes **down**
- All coordinates are in virtual display pixels as declared by `BEGIN (0x01)`
- The iPhone scales the virtual display to fill the screen — the ESP32 sketch
  always works in virtual pixel space regardless of iPhone screen resolution

---

## Heartbeat (WiFi and web)

The ESP32 sends `PING (0xF0)` every 3 seconds. The iPhone must reply with
`PONG (0xF1)` within 9 seconds or the ESP32 drops the connection.

BLE does not use the heartbeat — CoreBluetooth detects link loss natively via
the connection supervision timeout.

---

## BLE transport

- Service: Nordic UART Service (NUS) `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`
- TX characteristic (ESP32→iPhone, notify): `6E400003-B5A3-F393-E0A9-E50E24DCCA9E`
- RX characteristic (iPhone→ESP32, write): `6E400002-B5A3-F393-E0A9-E50E24DCCA9E`
- MTU: negotiated, typically 255 bytes (252 byte payload per packet)
- Both GFX and back-channel share the same characteristics

## WiFi transport

- Discovery: mDNS/Bonjour, service type `_uart._tcp`, domain `local.`
- Default port: 9000 (configurable in WiFiTransport constructor)
- Protocol: raw TCP byte stream — frames are self-delimiting via the 3-byte header
- Both GFX stream and back-channel share the same TCP connection
- Nagle algorithm disabled (`TCP_NODELAY`) for low-latency command delivery
- **Maximum frame size: 4096 bytes, header included** (`GFX_MAX_FRAME_BYTES`).
  The 16-bit length field allows more, but transports buffer whole frames, so the
  library never sends a larger one: `ESP32PhoneDisplay` drops an oversize command
  and prints `[GFX] cmd 0x.. frame of N bytes exceeds the 4096 byte limit -- dropped`.
  Bitmaps are cut into ~2 KB strips automatically (see `bitmap-protocol.md`); text is
  sent one character per frame; titles are limited to 128 characters.
  Receivers must accept frames up to this size.
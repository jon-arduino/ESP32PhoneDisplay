# ESP32PhoneDisplay

**Your Adafruit_GFX-style ESP32 sketch, drawn on your iPhone, iPad or any browser. No TFT to buy, wire or power.**  
**Use the high-res touchscreen you already own.**

Use an iPhone or iPad as a wireless display for your ESP32 project. Draw graphics, receive touch input, and build interactive UIs — all over BLE or WiFi, with no hardware display required.

The library speaks directly to the **RemoteGFX** app, [free on the App Store](https://apps.apple.com/app/remotegfx/id6777516724). The ESP32 sends compact binary drawing commands; the app renders them full-screen in real time.

**No app needed to start:** with the add-on library [ESP32WebDisplay](https://github.com/jon-arduino/ESP32WebDisplay), the ESP32 serves a web page that shows the same graphics and sends touch back. Open it in the browser of any phone, tablet or computer on the same WiFi network.

---

## Features

- **Adafruit GFX–compatible API** — pixels, lines, rectangles, circles, triangles, text, custom fonts, bitmaps. Not yet the newer shapes (ellipses, rotated rectangles) and some helpers: see [what is supported](docs/adafruit-gfx-compatibility.md)
- **BLE and WiFi transports** — BLE for zero-config simplicity, WiFi for high throughput
- **MultiTransport** — one phone over BLE, up to four over WiFi, up to four browsers (ESP32WebDisplay) and a real TFT, all from one drawing call. A classic ESP32 may run short of memory with all of them
- **DualTransport** *(deprecated, use MultiTransport)* — advertise BLE and WiFi simultaneously, switch seamlessly
- **RemoteTouchScreen** — Adafruit_TouchScreen–compatible touch input via back-channel
- **Compat layer** — drop-in replacement for Adafruit_TFTLCD sketches with minimal changes
- **Connection interval control** — tune BLE latency for games and real-time applications
- **Diagnostic counters** — back-channel parser stats for debugging

---

## Requirements

### Hardware
- ESP32 or ESP32-S3 (tested on ESP32-S3 DevKitC, ESP32 DevKit V1 and Heltec WiFi LoRa 32 V3)
- A display: an iPhone or iPad running [RemoteGFX](https://apps.apple.com/app/remotegfx/id6777516724) (iOS 18.6 or later), or any web browser with [ESP32WebDisplay](https://github.com/jon-arduino/ESP32WebDisplay)

### Arduino Libraries
- [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) — for `BleTransport` and `DualTransport`
- [AsyncTCP](https://github.com/ESP32Async/AsyncTCP) (ESP32Async fork, 3.3.8 or newer) — for `WiFiTransport` and `DualTransport`
- [Adafruit GFX Library](https://github.com/adafruit/Adafruit-GFX-Library) — for font types and compat layer

Install all three via the Arduino Library Manager or PlatformIO before using this library.

---

## Quick Start

### BLE — Minimal Example

```cpp
#include <ESP32PhoneDisplay.h>
#include <transport/BleTransport.h>

BleTransport      transport;
ESP32PhoneDisplay display(transport);

volatile bool paintPending = false;

void setup() {
    transport.onDisplayAvailable([](bool available) { if (available) paintPending = true; });
    transport.begin();
}

void loop() {
    if (paintPending) {                    // never draw inside a callback
        paintPending = false;
        display.begin(240, 320);
        display.fillScreen(0x0000);
        display.setCursor(20, 140);
        display.setTextColor(0xFFFF);
        display.setTextSize(3);
        display.print("Hello iPhone!");
        display.flush();
    }
}
```

Open RemoteGFX on your iPhone, tap **BLE**, select **ESP32-Display** — your message appears instantly.

### WiFi Example

```cpp
#include <ESP32PhoneDisplay.h>
#include <transport/WiFiTransport.h>

WiFiTransport     transport("your_ssid", "your_password");
ESP32PhoneDisplay display(transport);

volatile bool paintPending = false;

void setup() {
    transport.onDisplayAvailable([](bool available) { if (available) paintPending = true; });
    transport.begin();
}

void loop() {
    if (paintPending) {                    // never draw inside a callback
        paintPending = false;
        display.begin(240, 320);
        display.fillScreen(0x001F);        // blue
        display.flush();
    }
}
```

---

## Transport Selection

| Transport | Use when |
|-----------|----------|
| `BleTransport` | Simple setup, no WiFi credentials, up to ~1300 fillRect/s |
| `WiFiTransport` | Maximum throughput (~5500 fillRect/s), RTT monitoring |
| `MultiTransport` | Several displays at once: BLE, WiFi, browser and a real TFT |
| `DualTransport` | *Deprecated, use `MultiTransport`.* iPhone chooses BLE or WiFi at connect time |

### Performance Reference

| Mode | fillRect/s | KB/s | RTT avg |
|------|-----------|------|---------|
| BLE only | ~1300 | ~23 | — |
| WiFi + BLE coexist | ~3500 | ~65 | ~80ms |
| WiFi only (radio awake, the default while connected) | ~5500 | ~100 | ~35ms |

---

## API Reference

### ESP32PhoneDisplay

```cpp
ESP32PhoneDisplay display(transport);
```

#### Setup

```cpp
void begin(uint16_t w, uint16_t h);   // call once after transport connects
void fillScreen(Color color = 0x0000);
void flush();   // send GFX_CMD_FLUSH to phone + force immediate BLE send
void setRotation(uint8_t r);          // 0–3 (0 = portrait)
void invertDisplay(bool invert);
uint16_t width();
uint16_t height();
```

#### Drawing

The full list, with what is missing compared to Adafruit_GFX, is in
[docs/adafruit-gfx-compatibility.md](docs/adafruit-gfx-compatibility.md).

```cpp
// Pixels & lines
void drawPixel(int16_t x, int16_t y, Color color);
void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, Color color);
void drawFastHLine(int16_t x, int16_t y, int16_t w, Color color);
void drawFastVLine(int16_t x, int16_t y, int16_t h, Color color);

// Rectangles
void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, Color color);
void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, Color color);
void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color color);
void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color color);

// Circles & triangles
void drawCircle(int16_t x, int16_t y, int16_t r, Color color);
void fillCircle(int16_t x, int16_t y, int16_t r, Color color);
void drawTriangle(...);
void fillTriangle(...);

// Bitmaps (1-bit, Adafruit_GFX compatible)
void drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap,
                int16_t w, int16_t h, Color fg);
void drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap,
                int16_t w, int16_t h, Color fg, Color bg);
```

#### Text

Same names and behaviour as Adafruit_GFX. `print()` and `println()` work normally.

```cpp
void setCursor(int16_t x, int16_t y);
void setTextColor(Color color);
void setTextColor(Color fg, Color bg);
void setTextSize(uint8_t size);
void setTextWrap(bool wrap);
void setFont(const GFXfont *font);   // any GFXfont; the app keeps it after the first time it is sent
void cp437(bool enable = true);
```

`setFont()` takes any GFXfont, Adafruit's or one made with fontconvert, and the phone draws it
pixel for pixel like a TFT. The app ships with no fonts: the first time a sketch uses a font on a
connection, the library asks the phone whether it already keeps that font and sends it only if
not (FreeSans 9pt is about 1.8 KB). The app keeps every font it receives across launches, so each
font crosses the link once per phone, and a reconnect costs one short question.

```cpp
void setFontAskTimeout(uint32_t ms);   // longest wait for the phone's answer (default 1000, 0 = never ask)
FontStats fontStats() const;           // fonts asked about, kept by the phone, sent, and bytes sent
```

Call `setFont()` from `loop()`, not from a transport callback, because it may wait for the
answer. Apps without fonts get the built-in font, as before. The web page draws and keeps fonts
too, from ESP32WebDisplay 1.3. See `extras/tests/BLE_TftFontTest`.

#### Colors

Colors are 16-bit RGB565, same as Adafruit_GFX:

```cpp
#define BLACK   0x0000
#define WHITE   0xFFFF
#define RED     0xF800
#define GREEN   0x07E0
#define BLUE    0x001F
#define YELLOW  0xFFE0
#define CYAN    0x07FF
#define MAGENTA 0xF81F
```

#### Reading back what the phone shows

For tests that check themselves. The phone answers from its picture at the size given to
`begin()`, before the app scales it up, so pixel (x, y) is your pixel (x, y) and lines up with a
`GFXcanvas16` of the same size.

```cpp
bool readChecksum(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t *crc, uint32_t timeoutMs = 2000);
bool readPixels  (int16_t x, int16_t y, int16_t w, int16_t h, uint16_t *buf, uint32_t timeoutMs = 2000);
static uint32_t pixelChecksum(GFXcanvas16 &canvas, int16_t x, int16_t y, int16_t w, int16_t h);
static uint32_t pixelChecksum(const uint16_t *pixels, size_t count);
```

`readChecksum()` is cheap enough to run after every test page; `readPixels()` returns 2 bytes a
pixel, so read only the part that differs. Both flush first and wait for the answer. See
`extras/tests/BLE_SelfTest`, which draws pages into a canvas and on the phone and compares them.

#### Screen capture to PNG

For bug reports and docs. `captureScreen()` reads the phone's picture back a few rows at a time
(about 4 KB of RAM, no PSRAM needed) and prints it to a `Print`, usually `Serial`, as text lines
that start with `GFXCAP`. Save the Serial output and turn it into PNGs on your computer with
`extras/tools/capture2png.py`, which needs only Python 3 and skips every other line in the log.

This also works over the web with ESP32WebDisplay. With several displays, see below.

```cpp
bool captureScreen(Print &out, const char *label = nullptr,
                   int16_t x = 0, int16_t y = 0, int16_t w = 0, int16_t h = 0,   // 0 = to the edge
                   uint32_t timeoutMs = 3000);
static void captureCanvas(Print &out, GFXcanvas16 &canvas, const char *label = nullptr,
                          int16_t x = 0, int16_t y = 0, int16_t w = 0, int16_t h = 0);
```

```
python3 extras/tools/capture2png.py log.txt --scale 2      # writes <label>.png for each capture
python3 extras/tools/capture2png.py --port /dev/ttyUSB0    # or read the board directly (pyserial)
```

The script checks that every row arrived and that the checksum matches. A 320x240 screen is
150 KB of pixels: a few seconds over BLE and about 17 s of Serial at 115200 baud. See
`examples/4_Showcase/BLE_ScreenCapture`; `BLE_SelfTest` uses it to print the area of a failing page twice,
as the phone shows it and as expected.

**Other printing during a capture.** The capture waits for room in the Serial buffer and leaves
half of it free, but a print that doesn't wait can still push bytes out, on the S3's USB serial in
particular. `capture2png.py` reports every row it loses; capture again, with less printing if you can. Leave the
S3's Serial buffer at its default size: a bigger one lost more rows in testing. The loss was not seen
on a board with a USB-serial chip (ESP32 DevKit), where a capture takes much longer.

**Several displays.** `displays()` lists what is connected, longest connected first, and
`setReadSource()` chooses which one the three calls above read. Without a choice it is the longest
connected display that is showing and can be read. Only that display is asked.

```cpp
GfxDisplayInfo list[GFX_MAX_DISPLAYS];
uint8_t n = tft.displays(list, GFX_MAX_DISPLAYS);
for (uint8_t i = 0; i < n; i++)
    Serial.printf("%u %s %s\n", (unsigned)list[i].id, gfxDisplayTypeName(list[i].type), list[i].name);
tft.setReadSource(list[n - 1].id);     // the newest one; 0 = back to the default
```

A display's `name` is its IP address for WiFi and browsers, with ` (1)`, ` (2)` where several share
one. A display that reconnects gets a new `id`, so reading the old one fails. An attached TFT is
listed but cannot be read.

---

### BleTransport

```cpp
#include <transport/BleTransport.h>

BleTransport transport;
```

#### Setup

```cpp
void begin();                            // start BLE advertising

void onConnected(std::function<void()> cb);               // link up
void onDisconnected(std::function<void()> cb);            // link lost (the app reconnects by itself)
void onDisplayAvailable(std::function<void(bool)> cb);    // phone ready (true) / went to the background (false)
void onRedrawRequest(std::function<void()> cb);           // phone asks for a repaint

// Called when the phone presses button 1 (key='1') or button 2 (key='2')
void onKey(std::function<void(uint8_t key)> cb);

// Test aid: drop the link now; no advertising for holdOffMs (see "Connection loss")
void dropLink(uint32_t holdOffMs = 0);
```

#### Connection Interval

BLE connection interval controls how often data is exchanged. Lower = more responsive, more power. iOS minimum is 15ms. Default is iOS-negotiated (~25ms).

```cpp
// Set before begin() — applied 1.5s after iPhone connects (iOS settling time)
void setConnectionInterval(uint16_t minMs, uint16_t maxMs);

// Renegotiate on active connection
void updateConnectionInterval(uint16_t minMs, uint16_t maxMs);

// Query actual negotiated interval (0 if not yet known)
float connIntervalMs() const;

// Callback fired when iOS accepts or changes the interval
void onConnInterval(std::function<void(float intervalMs)> cb);
```

Example — latency-sensitive game:
```cpp
transport.setConnectionInterval(15, 30);   // request 15–30ms, iOS decides
transport.onConnInterval([](float ms) {
    Serial.printf("BLE interval: %.1fms\n", ms);
});
```

#### Diagnostics

```cpp
BackChannelParser::Stats bcStats() const;   // returns cumulative counters
void resetBcStats();
```

`Stats` fields:

| Field | Description |
|-------|-------------|
| `key1`, `key2` | Toolbar button 1 and 2 presses received |
| `touch` | Touch events received |
| `pong` | Ping responses received |
| `syncErrors` | Bytes discarded waiting for frame start |
| `overruns` | Buffer overrun resets |
| `invalidFrames` | Frames with invalid length field |
| `unknownCmds` | Unrecognised command bytes |

---

### WiFiTransport

```cpp
#include <transport/WiFiTransport.h>

WiFiTransport transport("ssid", "password");
WiFiTransport transport("ssid", "password", "hostname", 9000);   // full
```

#### Setup

```cpp
void begin();

// Optional SoftAP fallback if STA connection fails
void setSoftAP(const char *apSsid, const char *apPassword,
               uint32_t staTimeoutMs = 15000);

// Transmit buffer: call before begin(). See "Buffer size" below.
void setBufferSize(size_t bytes);

// Name on the network (name.local): call before begin()
void setDeviceName(const char *name);

// Ping interval and how long a silent phone is kept (default 3000, 9000)
void setHeartbeat(uint32_t pingIntervalMs, uint32_t pongTimeoutMs);

// Callbacks
void onConnected(std::function<void()> cb);
void onDisconnected(std::function<void()> cb);
void onKey(std::function<void(uint8_t key)> cb);

// Status
bool isConnected() const;
bool isInAPMode() const;

// Power management
// Default: modem sleep while no phone is connected, radio fully awake while one is
// (modem sleep delays pongs and touch events by 100-300 ms).
void setPowerSave(bool enable);                 // false = radio always awake
void setPowerSaveWhileConnected(bool enable);   // true  = also sleep while connected (battery; laggy)

// Test aid: close the connection now and refuse new ones for holdOffMs
// (simulates walking out of range). See "Connection loss" below.
void dropLink(uint32_t holdOffMs = 0);
```

#### Buffer size

What the sketch draws goes into a buffer on the ESP32, and each display is sent its copy from
there at its own pace. One buffer serves all four phones.

| Board | Default |
|---|---|
| No PSRAM (ESP32, ESP32-S3 without PSRAM) | 8 KB |
| With PSRAM | 16 KB |

To change it, call `setBufferSize()` before `begin()`:

```cpp
void setup() {
    transport.setBufferSize(32 * 1024);
    transport.begin();
}
```

- **Smallest:** 4 KB, the largest single command. A smaller value is raised to 4 KB.
- **Short of memory:** the library takes a smaller buffer, not less than 4 KB.
- **A larger buffer** rides out longer breaks in the link and lets more drawing be replayed to
  a display that joins. It does not make the link faster.
- **Replay on joining:** the buffer keeps everything drawn since the last `fillScreen()` or
  `begin()`, while that fits. A display that connects is painted from it, and the others are
  not redrawn. When it does not fit (a full-screen photo does not, at these sizes), the sketch is asked to
  draw the screen again, so register `onDisplayAvailable()` and repaint there. Sketches that
  clear the screen regularly fit most easily.
- **Memory while joining:** replaying takes a temporary copy of that history. Without the
  memory for it, the sketch is asked to repaint instead.
- **In a `MultiTransport`** WiFi phones and browsers (ESP32WebDisplay) share one buffer. The
  first of them to `begin()` sets its size, so call `setBufferSize()` on that one. BLE has a
  buffer of its own, fixed at 8 KB.

#### Diagnostics

```cpp
BackChannelParser::Stats bcStats() const;
void resetBcStats();
```

Same `Stats` struct as `BleTransport`. See BleTransport diagnostics section.

#### RTT Statistics (WiFi only)

WiFiTransport sends periodic pings and measures round-trip time:

```cpp
uint32_t rttLast()  const;   // ms
uint32_t rttMin()   const;
uint32_t rttMax()   const;
uint32_t rttAvg()   const;
uint32_t rttCount() const;
void     resetRttStats();
```

---

### MultiTransport

Several displays at once, from one sketch and with no change to the drawing code: any mix of BLE, WiFi (and the ESP32WebDisplay browser transport), plus one real TFT. Every display shows the same picture.

```cpp
#include <transport/BleTransport.h>
#include <transport/WiFiTransport.h>
#include <transport/MultiTransport.h>

BleTransport   ble;
WiFiTransport  wifi("ssid", "password");
MultiTransport transport;                   // the sketch talks only to this
ESP32PhoneDisplay display(transport);
RemoteTouchScreen ts(transport);

void setup() {
    transport.add(ble);                     // up to 4 transports
    transport.add(wifi);
    // transport.add(tft);                  // optional: a real Adafruit_GFX display (see below)
    transport.onDisplayAvailable([](bool on) { if (on) repaintPending = true; });   // as with one transport
    ble.begin();
    wifi.begin();
}
```

- **Joins and leaves:** `onDisplayAvailable(true)` fires when a BLE or custom display joins, and when the first WiFi phone or browser does, so the sketch repaints and the repaint goes to all displays. Further phones and browsers are painted from the buffer and the sketch hears nothing, unless the buffer no longer holds the picture. `false` fires only when the last display leaves.
- **Slow displays:** WiFi phones and browsers read one shared buffer: `flush()` returns as soon as the fastest of them has been handed the frame, and one that takes nothing for 10 s is disconnected. A BLE or custom transport throttles the sketch to its own speed, and is disconnected after accepting no data for 2 s (`setStallTimeoutMs()`).
- **Memory:** see [Buffer size](#buffer-size) for the buffer the displays read from.
- **Input owner:** one display owns touch and keys. Input from the others is ignored (never queued). After the owner has been silent for 2 s (`setInputIdleMs()`) and has no finger down, the first display to touch becomes the owner. `inputOwner()` tells who.
- **Real TFT:** `transport.add(tft)` takes any `Adafruit_GFX` display. Every drawing call is also made on it directly, as a plain Adafruit_GFX call; nothing is encoded or buffered for it. It is always there (`onDisplayAvailable(false)` never fires) and one TFT can be attached. Its touch panel: `transport.setLocalTouch(reader)`, polled by `RemoteTouchScreen`, same owner rule. `transport.localKey(k)` for a board button. Set the TFT up yourself and pass its size to `display.begin(w, h)`.
- **Display features:** the library asks each display what it supports (`GFX_CMD_VERSION_QUERY`); a display that does not answer is treated as protocol 1.0 with the baseline features. `transport.protocolLevel()` and `transport.caps()` give the common set.
- **Displays per transport:** one over BLE, up to four phones over WiFi and up to four browsers; a further one is refused. A classic ESP32 (no PSRAM) with BLE, WiFi and web together has little memory to spare: use one or two transports there, or an ESP32-S3 with PSRAM.
- **Single-transport sketches** do not change: `BleTransport`, `WiFiTransport` and `WebTransport` keep their API and callbacks.

Examples: `Multi_TouchPaint3` (BLE + WiFi), `Multi_TftTouchPaint3` (BLE + WiFi + a real TFT on the ESP32RemoteTFT hardware).

### DualTransport

**Deprecated:** use `MultiTransport` (BLE + WiFi becomes two `add()` calls, and more than two displays can be shown at once). `DualTransport` still works and is kept for existing sketches.

Wraps `BleTransport` and `WiFiTransport`. Both advertise simultaneously. Whichever connects first becomes active. Switching between transports is seamless.

```cpp
#include <transport/DualTransport.h>

DualTransport transport("ssid", "password");
DualTransport transport("ssid", "password", "hostname", 9000);   // full
```

```cpp
void begin();

// Callbacks
void onConnected(std::function<void()> cb);
void onDisconnected(std::function<void()> cb);
void onKey(std::function<void(uint8_t key)> cb);

// Status
bool        isBleActive()  const;
bool        isWifiActive() const;
const char* activeTransportName() const;   // "BLE", "WiFi", or "none"

// BLE connection interval (delegates to BleTransport)
void  setConnectionInterval(uint16_t minMs, uint16_t maxMs);
void  updateConnectionInterval(uint16_t minMs, uint16_t maxMs);
float connIntervalMs() const;
void  onConnInterval(std::function<void(float)> cb);

// WiFi RTT stats (delegates to WiFiTransport)
uint32_t rttLast() / rttMin() / rttMax() / rttAvg() / rttCount();
void     resetRttStats();

// Power management
// setPowerSave(false) shuts down BLE when WiFi connects — one-way, no BLE after.
void setPowerSave(bool enable);
```

---

### RemoteTouchScreen

Drop-in replacement for `Adafruit_TouchScreen` / `Adafruit_FT6206`. Receives touch from the iPhone's screen over the BLE or WiFi back-channel.

```cpp
#include <touch/RemoteTouchScreen.h>

RemoteTouchScreen ts(transport);
```

#### Setup

```cpp
// Call after transport connects (and after display.begin())
void begin(uint8_t mode = TOUCH_MODE_RESISTIVE,
           uint16_t interval_ms = 50);   // iPhone MOVE event rate in ms

void end();                               // disable touch
void setDelay(uint16_t interval_ms);      // change rate without reconnecting
```

#### Standard API — current position

Use this for games and UI where only the current finger position matters:

```cpp
TSPoint p = ts.getPoint();
if (p.z > RemoteTouchScreen::MINPRESSURE) {
    // p.x, p.y — virtual display coordinates
    // p.z — 128 (contact) or 0 (lifted)
}

bool touched  = ts.touched();
bool active   = ts.isActive();   // false if begin() called before transport connected
```

`getPoint()` always returns the most recent position and clears the path queue.

#### Path API — ordered history

Use this for drawing apps where every point in the finger's path matters:

```cpp
while (ts.available()) {
    TSPoint p = ts.getQueuedPoint();   // FIFO — oldest first
    if (p.z > RemoteTouchScreen::MINPRESSURE) {
        display.fillCircle(p.x, p.y, radius, color);
    }
}
display.flush();
```

#### Diagnostics

```cpp
uint8_t  available() const;        // queued point count
uint16_t queueOverflows() const;   // points dropped (radio stall indicator)
void     resetOverflows();
```

The queue holds 16 points, covering ~256ms of stall at 16ms intervals. A non-zero overflow count indicates a radio stall long enough to lose touch data.

---

### ESP32PhoneDisplay_Compat

Drop-in replacement for `Adafruit_TFTLCD`. Allows porting existing sketch code with minimal changes.

```cpp
#include <ESP32PhoneDisplay_Compat.h>

ESP32PhoneDisplay_Compat tft(transport, 240, 320);

tft.begin();            // instead of tft.reset() + tft.begin(id)
tft.fillScreen(BLACK);  // same as Adafruit_TFTLCD
tft.flush();            // call at end of frame — no equivalent in hardware driver
```

Also exposes `getTextBounds()` for text layout calculations.

---

### Custom Transport

Implement `GraphicsTransport` to use any channel:

```cpp
#include <GraphicsTransport.h>

class MyTransport : public GraphicsTransport {
public:
    void send(const uint8_t *data, uint16_t len) override {
        // write bytes to your channel
    }
    bool canSend() const override {
        return _connected;
    }
    // Optional: void flush() override { ... }
    // Optional: void reset() override { ... }
    // Optional: void onTouch(...) override { ... }
};
```

---

## Connection loss and reconnect

The ESP32 is always the master. The app clears its screen on every new connection, with touch off.

- **Over WiFi and web**, the library keeps what was drawn since the last `fillScreen()` or
  `begin()` and replays it to a display that connects, while it fits the [buffer](#buffer-size).
- **Over BLE**, nothing is replayed. The sketch has to draw the screen again.

So a sketch that should work over any transport, however long it has been running, keeps its own
model of what is on screen and repaints it in `onDisplayAvailable(true)`. `ts.begin(...)` (which
sends TOUCH_BEGIN) comes **last** in the repaint. The app ignores touch until it arrives, so it
doubles as the "display is current, send touch" handshake.

```cpp
volatile bool paintPending = false;
transport.onDisplayAvailable([](bool available) { if (available) paintPending = true; });

void loop() {
    if (paintPending) { paintPending = false; paintAll(); }   // never draw inside the callback
    ...
}

void paintAll() {
    display.begin(240, 320);       // phone resets, touch off
    display.setTitle("My app");
    // ... redraw everything from your model ...
    display.flush();
    ts.begin(TOUCH_MODE_RESISTIVE, 16);   // touch on, last
}
```

See `BLE_TouchPaint3` / `WiFi_TouchPaint3`: a dot ring buffer, one `paintAll()` used for both the first draw and every restore.

**Out of range.** BLE: the app reconnects by itself when the ESP32 advertises again (supervision timeout 2 s). WiFi and web: a display is dropped after 9 s without a sound from it, or 10 s without taking data, and reconnects by itself. A sketch that repaints in `onDisplayAvailable` needs no other code.

**Reference examples.** [`Web_Meter`](https://github.com/jon-arduino/ESP32WebDisplay/blob/main/examples/3_Survive_reconnect/Web_Meter/Web_Meter.ino) (simple) and [`Web_Breakout`](https://github.com/jon-arduino/ESP32WebDisplay/blob/main/examples/3_Survive_reconnect/Web_Breakout/Web_Breakout.ino) (a game) show how to structure a sketch so that it can repaint: state in variables, one function that draws the whole screen, and a flag set by the callbacks. They use a browser as the display, but the pattern is the same over BLE and WiFi.

**Testing without walking away.** `transport.dropLink(holdOffMs)` closes the link now and, for `holdOffMs`, keeps the phone from reconnecting (BLE: stops advertising; WiFi and web: refuses connections). The TouchPaint3 examples call it from Serial (`d` = now, `D` = 6 s, `L` = 20 s) and the PRG button.

**Frame size.** A single protocol frame is at most 4096 bytes including its header (`GFX_MAX_FRAME_BYTES`). `drawBitmap` / `drawRGBBitmap` split large images into strips automatically; a command that would exceed the limit is dropped with a `[GFX]` warning.

---

## Touch Input — Important Notes

### Logging from BLE Callbacks

BLE callbacks (`onKey`, `onConnected`, `onDisconnected`, `onDisplayAvailable`, `onConnInterval`) run on core 0 (the NimBLE host task). `Serial.printf()` is unreliable from this context because the ESP32's UART TX interrupt can be masked by NimBLE internal critical sections and flash cache operations.

**Espressif's documented solution** for logging from BLE callbacks is `ESP_DRAM_LOGx`:

```cpp
#include "esp_log.h"

transport.onKey([](uint8_t key) {
    ESP_DRAM_LOGI(DRAM_STR("APP"), "Key: %c", key);   // reliable
    // Serial.printf("Key: %c\n", key);                // unreliable
});
```

For app code that only prints from `loop()`, plain `Serial.printf()` is safe — `loop()` runs on core 1 which is not affected by NimBLE operations.

**Alternative pattern** — defer prints to `loop()` using a volatile flag:

```cpp
static volatile int _keyMsg = 0;   // set on core 0, printed on core 1

transport.onKey([](uint8_t key) {
    if (key == '1') _keyMsg = 1;
});

void loop() {
    if (_keyMsg) { Serial.println("Key 1"); _keyMsg = 0; }
    // ...
}
```

See [Espressif logging documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/system/log.html) and [flash concurrency constraints](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/spi_flash/spi_flash_concurrency.html) for full details.

### Touch Interval

The iPhone throttles touch MOVE events to `interval_ms` (default 50ms, 20Hz). Lower values give more responsive touch at the cost of more BLE/WiFi back-channel traffic.

```cpp
ts.begin(TOUCH_MODE_RESISTIVE, 16);   // ~60Hz — good for games
ts.begin(TOUCH_MODE_RESISTIVE, 50);   // ~20Hz — good for UI (default)
```

### BLE Connection Interval and Touch Responsiveness

At the default BLE connection interval (~25ms), touch events arrive at most once per interval. For latency-sensitive applications, request a shorter interval:

```cpp
transport.setConnectionInterval(15, 30);   // 15–30ms
```

iOS accepts as low as 15ms for foreground apps. The request is made 1.5 seconds after connect to allow iOS settling time.

---

## Frame Rate and Game Loops

BLE limits throughput to one notification per connection interval (~25ms = ~40fps). Each `send()` call blocks until the drain task has capacity. This naturally gates your loop to the BLE frame rate.

For fixed-rate game loops, use a millis-based frame budget:

```cpp
void loop() {
    uint32_t frameStart = millis();

    // game logic and drawing here
    tft.flush();

    // spin-wait for remainder — delay(1) yields to BLE stack
    while (millis() - frameStart < 33) delay(1);   // 33ms = ~30fps
}
```

`delay(1)` inside the spin-wait is essential — it yields to FreeRTOS, allowing the BLE drain task and UART TX ISR to run.

---

## Screen size and resolution

The sketch chooses the resolution, in `begin(w, h)`, and the app scales that screen to fit the
phone. It is not limited to the sizes of small TFTs: 1200 x 2400 works, and shapes cost the same
number of bytes at any size.

**Changing it:** call `begin()` again with the new size at any time. That starts the screen afresh,
so set the title, buttons, rotation and touch (`ts.begin()`) again, then redraw everything.

```cpp
void drawScreen(int w, int h) {
    display.begin(w, h);
    display.setTitle("My app");
    display.setButton1("Zoom");
    // ... draw, with coordinates worked out from w and h ...
    display.flush();
    ts.begin();
}
```

At high resolution:

- A 1-pixel line is hard to see. Draw thick lines with two `fillTriangle` calls.
- `setTextSize()` enlarges a small font in blocks. Use large GFXfonts for smooth text.
- Large bitmaps are slow to send: a full 960 x 1800 picture is about 3.5 MB.
- A screen with a different shape from the phone's shows black bars.

A sketch cannot yet ask a display for its own size.

---

## Examples

The folders say who each example is for; the Arduino IDE shows them as submenus. Each sketch says the same at the top.
Start with one transport: it needs the least memory.

| Group | For | Example | Transport | What it shows |
|---|---|---|---|---|
| **1 Start here** | your first sketch | `BLE_HelloWorld` | BLE | a screen on the phone, and reconnecting |
| | | `WiFi_HelloWorld` | WiFi | the same over WiFi |
| | | `BLE_TouchPaint` | BLE | touch, as simply as possible |
| **2 Port a sketch** | moving TFT code over with few changes | `Breakout` | BLE | a classic game, logic unchanged |
| | | `Port_GraphicsTest` | BLE | Adafruit's `graphicstest`; the header lists every change |
| | | `GFX_Pointer` | BLE | code that needs an `Adafruit_GFX` pointer |
| **3 Survive reconnects** | apps that repaint themselves | `BLE_TouchPaint3` | BLE | keeps its own model of the screen |
| | | `WiFi_TouchPaint3` | WiFi | the same over WiFi |
| **4 Showcase** | seeing what is possible | `Breakout2` | BLE | fixed frame rate, full screen management |
| | | `Multi_TouchPaint3` | BLE + WiFi | two displays at once |
| | | `Multi_TftTouchPaint3` | BLE + WiFi + TFT | the same plus a real TFT |
| | | `WiFi_DemoReel` | WiFi | classic Adafruit_GFX and TFT_eSPI demos |
| | | `HighRes_Instruments` | BLE + WiFi | a dial, chart and readouts at 1200 x 2400 |
| | | `BLE_Telemetry` | BLE | live readings |
| | | `BLE_TouchButtons` | BLE | touch buttons |
| | | `BLE_ScreenCapture` | BLE | the phone's screen as a PNG |
| | | `CustomTransport` | your own | adding a transport |

Test sketches are in `extras/tests`.

For a browser as the display, see the examples in [ESP32WebDisplay](https://github.com/jon-arduino/ESP32WebDisplay).

---

### Building and running the examples

`extras/tools/esp.py` builds, flashes and monitors any example on an ESP32-S3 or a classic ESP32
DevKit, without a PlatformIO project of your own. It needs PlatformIO.

    extras/tools/esp.py run          # pick an example from a menu

It also runs the regression tests. The tests that build the iOS app need its source, which is not
public. See [extras/tools/README.md](extras/tools/README.md).

---

## Installation

### Arduino IDE

Library Manager: search for **ESP32PhoneDisplay** and install it with its dependencies.

### PlatformIO

Add to `platformio.ini`:

```ini
lib_deps =
    h2zero/NimBLE-Arduino @ ^2.0.0
    ESP32Async/AsyncTCP @ ^3.3.8
    adafruit/Adafruit GFX Library @ ^1.11.0
    https://github.com/jon-arduino/ESP32PhoneDisplay.git
```

---

## iOS App

**RemoteGFX** for iPhone and iPad is [free on the App Store](https://apps.apple.com/app/remotegfx/id6777516724). Its built-in Graphics Demo
runs without any hardware. The app supports:

- BLE connection — tap Bluetooth, select your device
- WiFi connection — tap Wi-Fi and select your device (found by name on your network)
- Up to two toolbar buttons (`setButton1/2`, labels of up to 8 characters) — presses arrive as `onKey` callbacks in your sketch
- Full-screen touch — coordinates mapped to virtual display space
- Auto-reconnect

---

## Architecture

```
sketch (loop, core 1)
    │
    ├── ESP32PhoneDisplay / ESP32PhoneDisplay_Compat
    │       encodes GFX commands as compact binary
    │
    ├── GraphicsTransport (abstract)
    │       ├── BleTransport    → NimBLE notifications (core 0 drain task)
    │       ├── WiFiTransport   → AsyncTCP writes (core 0 background task), up to four phones
    │       ├── WebTransport    → WebSocket and web page (ESP32WebDisplay), up to four browsers
    │       ├── DualTransport   → wraps both, active one receives sends (deprecated)
    │       └── MultiTransport  → up to 4 transports at once, plus a real TFT that gets plain
    │                           Adafruit_GFX calls; owns the input rule
    │
    └── RemoteTouchScreen
            registers onTouch callback with transport
            queues touch events from iPhone back-channel
            app reads via getPoint() or getQueuedPoint()
```

Back-channel (iPhone → ESP32) carries:
- Touch DOWN / MOVE / UP events
- Button 1 / Button 2 presses (`onKey`)
- Pong responses (WiFi heartbeat)
- Display-available (connected, ready, in the background) and redraw requests (came back to the foreground)

---

## License

MIT License — see LICENSE file.

Original Breakout example by Enrique Albertos (public domain).
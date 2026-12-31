# ESP32PhoneDisplay

Use an iPhone as a wireless display for your ESP32 project. Draw graphics, receive touch input, and build interactive UIs — all over BLE or WiFi, with no hardware display required.

The library speaks directly to the **RemoteGraphics iOS app** (coming soon to the App Store). The ESP32 sends compact binary drawing commands; the iPhone renders them full-screen in real time.

**No app needed to start:** with the add-on library [ESP32WebDisplay](https://github.com/jon-arduino/ESP32WebDisplay), the ESP32 serves a web page that shows the same graphics and sends touch back. Open it in the browser of any phone, tablet or computer on the same WiFi network.

---

## Features

- **Adafruit GFX–compatible API** — pixels, lines, rectangles, circles, triangles, text, bitmaps
- **BLE and WiFi transports** — BLE for zero-config simplicity, WiFi for high throughput
- **MultiTransport** — up to four displays at once (iPhone over BLE, iPhone over WiFi, a browser, a real TFT), one drawing call for all of them
- **DualTransport** *(deprecated, use MultiTransport)* — advertise BLE and WiFi simultaneously, switch seamlessly
- **RemoteTouchScreen** — Adafruit_TouchScreen–compatible touch input via back-channel
- **Compat layer** — drop-in replacement for Adafruit_TFTLCD sketches with minimal changes
- **Connection interval control** — tune BLE latency for games and real-time applications
- **Diagnostic counters** — back-channel parser stats for debugging

---

## Requirements

### Hardware
- ESP32 or ESP32-S3 (tested on Heltec WiFi LoRa 32 V3)
- A display: an iPhone running the RemoteGraphics iOS app (coming soon), or any web browser with [ESP32WebDisplay](https://github.com/jon-arduino/ESP32WebDisplay)

### Arduino Libraries
- [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) — for `BleTransport` and `DualTransport`
- [AsyncTCP](https://github.com/me-no-dev/AsyncTCP) — for `WiFiTransport` and `DualTransport`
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

static volatile bool _redrawPending  = false;
static volatile bool _displayOffline = false;

void setup() {
    transport.setDeviceName("MyESP32");   // appears in app BLE device list

    transport.onDisplayAvailable([](bool available) {
        if (available) { _displayOffline = false; _redrawPending = true; }
        else             _displayOffline = true;
    });
    transport.onRedrawRequest([]() { _redrawPending = true; });
    transport.onConnected([]()     { _redrawPending = true; });
    transport.onDisconnected([]()  { _displayOffline = true; });
    transport.begin();
}

void loop() {
    if (_displayOffline) { delay(100); return; }
    if (_redrawPending) {
        _redrawPending = false;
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

Open the RemoteGraphics app on your iPhone, tap **BLE**, select **MyESP32** — your message appears instantly.

### WiFi Example

```cpp
#include <ESP32PhoneDisplay.h>
#include <transport/WiFiTransport.h>

WiFiTransport     transport("your_ssid", "your_password");
ESP32PhoneDisplay display(transport);

static volatile bool _redrawPending  = false;
static volatile bool _displayOffline = false;

void setup() {
    transport.setDeviceName("MyESP32");   // mDNS: MyESP32.local
    transport.onDisplayAvailable([](bool available) {
        if (available) { _displayOffline = false; _redrawPending = true; }
        else             _displayOffline = true;
    });
    transport.onRedrawRequest([]() { _redrawPending = true; });
    transport.onConnected([]()     { _redrawPending = true; });
    transport.onDisconnected([]()  { _displayOffline = true; });
    transport.begin();
}

void loop() {
    if (_displayOffline) { delay(100); return; }
    if (_redrawPending) {
        _redrawPending = false;
        display.begin(240, 320);
        display.fillScreen(0x001F);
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
| WiFi only (`setPowerSave(false)`) | ~5500 | ~100 | ~35ms |

---

## API Reference

### ESP32PhoneDisplay

```cpp
ESP32PhoneDisplay display(transport);
```

#### Setup

```cpp
void begin(uint16_t w, uint16_t h);   // call once after transport connects
void fillScreen(Color color = 0x0000); // fill screen — Adafruit_GFX compatible
void flush();   // send GFX_CMD_FLUSH to phone + force immediate BLE send
void setRotation(uint8_t r);          // 0–3 (0 = portrait)
void invertDisplay(bool invert);
uint16_t width();
uint16_t height();
```

#### Drawing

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

Compatible with Adafruit_GFX text API. `print()` and `println()` work normally.

```cpp
void setCursor(int16_t x, int16_t y);
void setTextColor(Color color);
void setTextColor(Color fg, Color bg);
void setTextSize(uint8_t size);
void setTextWrap(bool wrap);
void setFont(const GFXfont *font);
void cp437(bool enable = true);
```

#### Colors

Colors are 16-bit RGB565, same as Adafruit_GFX. Include `Colors.h` for the
full set of named constants plus Adafruit driver aliases (ST77XX_*, ILI9341_*,
HX8357_*, SSD1351_*):

```cpp
#include <Colors.h>   // replaces Adafruit display driver color constants
```

Or define your own:

```cpp
#define BLACK   0x0000
#define WHITE   0xFFFF
#define RED     0xF800
#define GREEN   0x07E0
#define BLUE    0x001F
#define YELLOW  0xFFE0
#define CYAN    0x07FF
#define MAGENTA 0xF81F
// ... see Colors.h for full list including NAVY, ORANGE, PINK, GREY, etc.
```

---

### BleTransport

```cpp
#include <transport/BleTransport.h>

BleTransport transport;
```

#### Setup

```cpp
void begin();   // start BLE advertising

// Set BLE advertising name. Default: "ESP32-Display".
// Call before begin(). Use unique names for multi-device deployments.
void setDeviceName(const char* name);

// Called when display becomes available (true) or offline (false).
// available=true: fires ~100ms after connect and on app foreground return.
// available=false: fires on app background, phone lock, or disconnect.
// Primary signal for pausing/resuming drawing. See docs/transport.md.
void onDisplayAvailable(std::function<void(bool)> cb);

// Called after app returns from background — display state may be stale.
// Also fires on BLE reconnect in some app versions. See docs/transport.md.
void onRedrawRequest(std::function<void()> cb);

// Called when BLE connection is established at the transport level.
// Use as fallback draw trigger if onDisplayAvailable doesn't fire.
void onConnected(std::function<void()> cb);

// Called when BLE connection drops. Sets display offline immediately —
// on an abrupt drop, onDisplayAvailable(false) may not arrive from the app.
void onDisconnected(std::function<void()> cb);

// Called when iPhone presses T1 (key='1') or T2 (key='2') in the app
void onKey(std::function<void(uint8_t key)> cb);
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
| `key1`, `key2` | T1/T2 button presses received |
| `touch` | Touch events received |
| `pong` | Ping responses received |
| `redrawRequests` | BC_CMD_REDRAW_REQUEST received |
| `displayAvailable` | BC_CMD_DISPLAY_AVAILABLE received |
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

// Set mDNS hostname. Default: "esp32-display" (resolves as esp32-display.local).
// Call before begin(). Use unique names for multi-device deployments.
// SoftAP SSID is set separately via setSoftAP().
void setDeviceName(const char* name);

// Optional SoftAP fallback if STA connection fails
void setSoftAP(const char *apSsid, const char *apPassword,
               uint32_t staTimeoutMs = 15000);

// Callbacks — same semantics as BleTransport
void onDisplayAvailable(std::function<void(bool)> cb);
void onRedrawRequest(std::function<void()> cb);
void onConnected(std::function<void()> cb);
void onDisconnected(std::function<void()> cb);
void onKey(std::function<void(uint8_t key)> cb);

// Status
bool isConnected() const;
bool isInAPMode() const;

// Power management — disables WiFi modem sleep for lower latency
void setPowerSave(bool enable);   // false = radio always awake; default: sleep only while idle
```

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

- **Joins and leaves:** `onDisplayAvailable(true)` fires whenever any display joins, so the sketch repaints and the repaint goes to all displays. `false` fires only when the last display leaves.
- **Slow displays:** the sketch is throttled to the slowest display; a display that accepts no data for 2 s (`setStallTimeoutMs()`) is disconnected and the others carry on.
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

// Set device name for BLE advertising and WiFi mDNS hostname.
// Default: "ESP32-Display" (BLE) / "esp32-display" (mDNS).
// SoftAP SSID is set separately via setSoftAP().
void setDeviceName(const char* name);

// Callbacks — same semantics as BleTransport and WiFiTransport
void onDisplayAvailable(std::function<void(bool)> cb);
void onRedrawRequest(std::function<void()> cb);
void onConnected(std::function<void()> cb);
void onDisconnected(std::function<void()> cb);
void onKey(std::function<void(uint8_t key)> cb);

// Status
bool        isBleActive()  const;
bool        isWifiActive() const;
const char* activeTransportName() const;   // "ble", "wifi", or "none"

// BLE connection interval (delegates to BleTransport)
void  setConnectionInterval(uint16_t minMs, uint16_t maxMs);
void  updateConnectionInterval(uint16_t minMs, uint16_t maxMs);
float connIntervalMs() const;
void  onConnInterval(std::function<void(float)> cb);

// WiFi RTT stats (delegates to WiFiTransport)
uint32_t rttLast() / rttMin() / rttMax() / rttAvg() / rttCount();
void     resetRttStats();

// Power management — see docs/transport.md for implications on radio switching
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

`Adafruit_GFX` subclass — only needed when a library requires an
`Adafruit_GFX*` pointer (e.g. `Adafruit_GFX_Button::initButtonUL()`).
For all other porting, use native `ESP32PhoneDisplay` directly.

```cpp
#include <ESP32PhoneDisplay_Compat.h>

// Dual-object pattern — compat for the pointer, native for your own drawing
ESP32PhoneDisplay_Compat tft(transport, 240, 320);   // satisfies Adafruit_GFX*
ESP32PhoneDisplay        display(transport);          // for all your own drawing

tft.begin();    // establishes session for both — do NOT call display.begin()
thirdPartyLib.init(&tft);     // pass compat where Adafruit_GFX* required
display.fillRect(...);        // your drawing via native (fast)
display.flush();
```

Text rendering through compat decomposes each glyph into pixel-level BLE
commands — significantly more traffic than native. Use native for all drawing
you control. See the `GFX_Pointer` example for the three approaches to
`Adafruit_GFX*` compatibility.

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

## Touch Input — Important Notes

### Logging from BLE Callbacks

BLE callbacks (`onKey`, `onConnected`, `onDisconnected`, `onConnInterval`) run on core 0 (the NimBLE host task). `Serial.printf()` is unreliable from this context because the ESP32's UART TX interrupt can be masked by NimBLE internal critical sections and flash cache operations.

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
| | | `BLE_Telemetry` | BLE | live readings |
| | | `BLE_TouchButtons` | BLE | touch buttons |
| | | `BLE_ScreenCapture` | BLE | the phone's screen as a PNG |
| | | `CustomTransport` | your own | adding a transport |

Test sketches are in `extras/tests`.

For a browser as the display, see the examples in [ESP32WebDisplay](https://github.com/jon-arduino/ESP32WebDisplay).

---

## Installation

### PlatformIO (recommended)

Add to `platformio.ini`:

```ini
lib_deps =
    h2zero/NimBLE-Arduino @ ^2.0.0
    me-no-dev/AsyncTCP @ ^1.1.1
    adafruit/Adafruit GFX Library @ ^1.11.0
    # ESP32PhoneDisplay from local path or GitHub
```

### Arduino IDE

1. Download this repository as a ZIP
2. Sketch → Include Library → Add .ZIP Library
3. Install `NimBLE-Arduino`, `AsyncTCP`, and `Adafruit GFX Library` from Library Manager

---

## iOS App

**RemoteGraphics** is coming soon to the App Store. Until then, use a web browser as the display (see the top of this page). The app supports:

- BLE connection — tap BLE, select your device
- WiFi connection — tap WiFi, enter hostname or IP
- T1 / T2 buttons — sent as `onKey` callbacks to your sketch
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
    │       ├── WiFiTransport   → AsyncTCP writes (core 0 background task)
    │       ├── DualTransport   → wraps both, active one receives sends (deprecated)
    │       └── MultiTransport  → up to 4 transports at once, plus a real TFT that gets plain
    │                           Adafruit_GFX calls; throttles to the slowest, owns the input rule
    │
    └── RemoteTouchScreen
            registers onTouch callback with transport
            queues touch events from iPhone back-channel
            app reads via getPoint() or getQueuedPoint()
```

Back-channel (iPhone → ESP32) carries:
- Touch DOWN / MOVE / UP events
- T1 / T2 key presses
- Pong responses (WiFi heartbeat)

---

## License

MIT License — see LICENSE file.

Original Breakout example by Enrique Albertos (public domain).
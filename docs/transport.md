# Transport Architecture

ESP32PhoneDisplay separates the graphics API from the communication channel
via the `GraphicsTransport` abstract base class. Two transports are provided:
`BleTransport` (BLE/Nordic UART) and `WiFiTransport` (AsyncTCP/mDNS).
You can also implement a custom transport for any channel.

---

## WiFiTransport

### Architecture

`WiFiTransport` serves up to four iPhones and iPads over TCP, all showing the same picture; a
fifth is refused. `onConnected` fires for the first and `onDisconnected` when the last leaves.
The buffering is `GfxClients`, the same code that serves browsers.  What the two transports
present to the sketch and to `MultiTransport` is one class, `GfxClientTransport`
(`src/transport/GfxClientTransport.h`); `WiFiTransport` adds only the network code.

```
send()  → appends ONE complete frame to the outgoing buffer (waits while it is full)
flush() → returns when the fastest display has been handed what is waiting (no wait inside a callback)
background task (core 0):
    - sends what is waiting, in pieces of up to 2 KB
    - puts the ping between frames, never inside one
    - drops a phone that has sent nothing for 9 s, or taken nothing for 10 s
```

The buffer is 8 KB, or 16 KB with PSRAM; `setBufferSize()` changes it (see
[Buffer size](../README.md#buffer-size)). It keeps what was
drawn since the last `fillScreen()` or `begin()` while that fits, and a phone that connects
is painted from it, also with what was drawn while no phone was there.

In a `MultiTransport`, `WiFiTransport` and the browser transport (ESP32WebDisplay) read one
shared buffer, so each command is stored once. A display that joins is painted from it and
the others are not redrawn; the sketch is asked to redraw only when the picture no longer
fits. `BleTransport` and custom transports get their own copy, as before.

### Frame size limit

**Largest frame: 4096 bytes including the 4-byte header** (`GFX_MAX_FRAME_BYTES`,
the smallest buffer a transport may have).

`ESP32PhoneDisplay` enforces this for every transport: a larger command is dropped
and a warning is printed.  Bitmaps are never affected because the library sends them
as strips of about 2 KB (`GFX_BITMAP_STRIP_BYTES`).  Only a single bitmap *row* wider
than the limit (RGB565 wider than 2042 pixels) can be refused.

A transport's `send()` called directly with a larger frame also refuses it:
```
[WiFi] send(): N byte frame exceeds the M byte buffer -- dropped
```
(Without this check, `send()` would wait forever for room that can never appear.)

Large images need no special handling: call `drawBitmap()` / `drawRGBBitmap()` with any
size and the library strips it.  A 240×320 RGB565 image (153,600 bytes) goes out as
about 75 strips.

### Ping/pong heartbeat

WiFiTransport sends a ping to the iPhone every 3 seconds (configurable).
If no pong is received within 9 seconds, the connection is dropped and
the iPhone can reconnect. This detects silent TCP disconnects.

RTT statistics are tracked by the `PingPong` class and exposed via:
```cpp
transport.rttLast();   // most recent RTT in ms
transport.rttMin();    // minimum RTT seen
transport.rttAvg();    // running average
transport.rttMax();    // maximum RTT seen
transport.rttCount();  // number of pongs received
transport.resetRttStats();
```

Callbacks:
```cpp
transport.onRtt([](uint32_t rttMs) {
    Serial.printf("RTT: %u ms\n", rttMs);
});
transport.onFirstPong([]() {
    Serial.println("iPhone confirmed responsive");
});
```

### Nagle algorithm

`WiFiTransport` disables the Nagle algorithm (`TCP_NODELAY`) on connect.
This ensures small GFX commands are sent immediately rather than waiting
for TCP ACKs. Critical for low-latency touch and real-time display updates.

### Configuration

```cpp
WiFiTransport transport("MySSID", "MyPassword", "esp32-display");

// Optional SoftAP fallback if home network unavailable
transport.setSoftAP("ESP32-Display", "display123", 15000);

// Adjust heartbeat (default: 3s interval, 9s timeout)
transport.setHeartbeat(5000, 15000);

transport.begin();
```

### Nothing required in loop()

The transport task manages heartbeat and auto-flush automatically.
Explicit `flush()` is recommended at frame boundaries but not required.

---

## BleTransport

Uses Nordic UART Service (NUS) over NimBLE-Arduino.

### Architecture

An `xStreamBuffer` (8KB) decouples the graphics thread from the BLE radio.
A drain task on core 0 pulls commands from the buffer and sends BLE
notifications as fast as the connection allows:

```
send()  → writes framed packet into 8KB stream buffer (never blocks on radio)
flush() → sends GFX_CMD_FLUSH marker + wakes drain task for immediate send
drain task (core 0):
    - sleeps until notified by flush() or timer
    - drains stream buffer into BLE notifications (up to MTU per notification)
    - auto-flushes if bytes are idle in the buffer
```

### Auto-flush

The drain task auto-flushes buffered commands if they sit idle for more than
one connection interval. Calling `flush()` explicitly is recommended at frame
boundaries — it ensures deterministic delivery and keeps packet count
predictable — but is not strictly required for simple displays.

### Callbacks

All BLE callbacks fire on core 0 (the NimBLE host task). Never call display
functions, `Serial.print()`, or any blocking operation from a callback.
Set a volatile flag and act on it in `loop()` instead. See the examples and
the logging note in the main README for details.

```cpp
// Called when BLE connects. Use as fallback draw trigger if onDisplayAvailable
// doesn't fire first. A double-draw if both fire is harmless.
transport.onConnected([]() { ... });

// Called when BLE drops. Sets display offline immediately — on an abrupt drop,
// onDisplayAvailable(false) may not arrive from the app.
transport.onDisconnected([]() { ... });

// Called when iPhone presses T1 (key='1') or T2 (key='2') toolbar button.
transport.onKey([](uint8_t key) { ... });

// Called when iOS accepts or changes the BLE connection interval.
transport.onConnInterval([](float intervalMs) { ... });
```

### onRedrawRequest

```cpp
transport.onRedrawRequest([]() { ... });
```

The iPhone app sends `BC_CMD_REDRAW_REQUEST` in two situations:

**1. After BLE reconnect.**
The iPhone's framebuffer persists across a BLE disconnect — the display
shows stale content, not a blank screen. When BLE reconnects, any commands
the ESP32 sends are applied on top of that stale state, producing a garbled
display. The app sends `BC_CMD_REDRAW_REQUEST` to ask the ESP32 to rebuild
the full screen from scratch.

**2. When the app returns to the foreground.**
If the user switches to another app and back, BLE stays connected the whole
time but the app may not have rendered commands received while backgrounded.
The display state is unknown. The app sends `BC_CMD_REDRAW_REQUEST` on
foreground so the ESP32 can rebuild a coherent display — even though BLE
was never dropped.

`onConnected` alone cannot cover case 2. Register `onDisplayAvailable` and
`onRedrawRequest` together for complete coverage:

```cpp
transport.onDisplayAvailable([](bool available) {
    if (available) { _displayOffline = false; _redrawPending = true; }
    else             _displayOffline = true;
});
transport.onRedrawRequest([]() {
    _redrawPending = true;    // set flag — act in loop(), not here
});
// onConnected as fallback draw trigger, onDisconnected as safety net
transport.onConnected([]()    { _redrawPending = true; });
transport.onDisconnected([]() { _displayOffline = true; });
```

For static displays that never update, `onRedrawRequest` is still recommended
— without it a reconnect or app-switch leaves stale content on screen until
the next draw call.

### Connection interval

BLE connection interval controls how often data is exchanged. Lower interval
= more responsive, higher power draw. iOS minimum is 15ms. Default is
iOS-negotiated (~25ms).

```cpp
// Set before begin() — applied after iOS settling time on connect
transport.setConnectionInterval(15, 30);   // request 15–30ms

// Renegotiate on an active connection
transport.updateConnectionInterval(15, 30);

// Query current interval (0 if not yet known)
float ms = transport.connIntervalMs();
```

For latency-sensitive applications (games, touch paint), WiFi transport
gives significantly lower and more consistent latency than BLE.

### Diagnostics

```cpp
BackChannelParser::Stats s = transport.bcStats();
transport.resetBcStats();
```

See main README for `Stats` field descriptions.

---

## MultiTransport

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


---

## DualTransport

**Deprecated:** use `MultiTransport` (BLE + WiFi becomes two `add()` calls, and more than two displays can be shown at once). `DualTransport` still works and is kept for existing sketches.

`DualTransport` (in `src/transport/DualTransport.h`) wraps both
`BleTransport` and `WiFiTransport`. Whichever transport the iPhone
connects via becomes active. Switching transports is seamless —
disconnect on one and connect on the other.

```cpp
#include <transport/DualTransport.h>

DualTransport transport("MySSID", "MyPassword", "esp32-display");
ESP32PhoneDisplay display(transport);

void setup() {
    transport.onConnected([]() {
        Serial.printf("Connected via %s\n", transport.activeTransportName());
        display.begin(240, 320);
    });
    transport.begin();
}
```

---

## Custom transport

Implement `GraphicsTransport` for any channel:

```cpp
#include <GraphicsTransport.h>

class MyTransport : public GraphicsTransport {
public:
    void send(const uint8_t *data, uint16_t len) override {
        // deliver bytes to your channel
        // must handle up to GFX_MAX_FRAME_BYTES (4096) per call; one call = one whole frame
    }

    bool canSend() const override {
        return _ready;
    }

    void flush() override {
        // drain internal buffer if any
    }

    void reset() override {
        // discard buffered data on disconnect
    }
};
```

### Several displays on one channel

If your channel can have more than one display connected (a server does, a serial line does not),
use `GfxClients.h`. It shares one buffer between them, paints a newcomer from the history, and keeps
the input-owner rule. Implement `GfxClientLink` (`ready`, `write`, `close`) and tell it who arrives
(`add`), leaves (`remove`) and what they send (`receive`). Then forward `send()` to it, and call
`drain()` and `service()` from your task. Return `true` from `keepsHistory()`. `WebTransport` in
ESP32WebDisplay is the example.

### Design guidelines

**`send()` should return quickly.** Buffer internally and drain in a
background task if your channel is slow. Never block for more than a
few milliseconds.

**`canSend()` is checked before every command.** If false, the command
is silently dropped.

**`flush()` marks frame boundaries.** If you buffer, drain here.
If you send immediately in `send()`, leave as no-op.

**`reset()` discards buffered data.** Called on reconnect to clear
stale commands queued before the connection dropped.

### Thread safety

If `send()` may be called from multiple FreeRTOS tasks, protect your
buffer with a mutex (see `WiFiTransport`), or use an SPSC ring buffer (no mutex
needed for single producer/consumer).

### Wire protocol

The bytes passed to `send()` are complete framed GFX packets:
```
[0xA5][lenLo][lenHi][cmd][payload...]
```
Your transport delivers them intact to the iPhone. See [protocol.md](protocol.md)
for the full wire format.

---

## Choosing a transport

| Factor              | BLE              | WiFi             |
|---------------------|------------------|------------------|
| Setup               | Zero config      | SSID + password  |
| Latency             | 15–45ms          | 1–5ms            |
| Throughput          | ~20 KB/s         | ~500 KB/s        |
| Range               | ~10m             | ~50m             |
| Best for            | Simple displays  | Touch, animation |
| Away from network   | Always works     | Use SoftAP       |

---

## BLE vs WiFi — choosing a transport

Both transports deliver comparable performance for typical display applications
once configured correctly (connection interval set, `setNoDelay` active). The
choice comes down to your deployment context.

### BLE

**Benefits:**
- No network infrastructure needed — works anywhere, any location
- Simpler user experience — no credentials, no network joining
- Lower power consumption
- Automatic discovery — iPhone sees the device by name in the app

**Limitations:**
- Fixed connection interval (minimum 15ms, iOS negotiated) — caps throughput
- Shared 2.4GHz antenna with WiFi on ESP32 — interference when both active
- Range typically 10–30m line of sight

**Best for:** portable devices, field use, consumer products, any situation
where you don't control the network environment.

### WiFi

**Benefits:**
- Higher throughput ceiling — no fixed connection interval
- Works across a network — device can be anywhere on the LAN
- More familiar debugging tools (ping, Wireshark, etc.)
- SoftAP mode — direct iPhone→ESP32 connection without a router

**Limitations:**
- Requires WiFi credentials or SoftAP setup
- Higher power consumption
- Shared 2.4GHz antenna with BLE on ESP32
- TCP connection management adds complexity

**Best for:** fixed installations, lab/workshop use, high-throughput
applications, any situation where network infrastructure exists.

### DualTransport (deprecated, use `MultiTransport`)

Advertises both simultaneously — iPhone connects via whichever it chooses.
The active transport is reported via `activeTransportName()`. Auto-switches
when one disconnects and the other connects.

The 2.4GHz antenna sharing cost is real but manageable for most applications.
For demanding use cases requiring full performance from both radios
simultaneously, consider an ESP32 variant with an external antenna or a
module with dedicated antenna switching hardware.

### Performance in practice

With the library configured correctly, both transports feel comparable for
touch drawing and game input:

- **BLE** — set `transport.setConnectionInterval(15, 15)` for games and
  touch apps. Without this, iOS default (30–100ms) severely limits update rate.
- **WiFi** — `setNoDelay(true)` is set automatically. Auto-flush at 25ms.
  No equivalent of the connection interval bottleneck.

Neither transport requires manual flush rate tuning for typical use.

---

## Device naming

All transports advertise with a default name of **"ESP32-Display"** (BLE)
and **"esp32-display"** (WiFi mDNS). Call `setDeviceName()` before `begin()`
to override:

```cpp
transport.setDeviceName("PaintStation");
transport.begin();
```

This sets the BLE advertising name and WiFi mDNS hostname. The SoftAP SSID
(if used) is set separately via `setSoftAP()` — pass the same name if you
want them to match:

```cpp
transport.setDeviceName("PaintStation");
transport.setSoftAP("PaintStation", "mypassword");
transport.begin();
```

### Multi-device setups

Two devices advertising with identical names cause problems:

- **BLE** — both appear as identical entries in the app's device list. Users
  cannot tell them apart.
- **WiFi mDNS** — collision detection renames one unpredictably
  (e.g., "esp32-display-2").
- **SoftAP** — two APs with the same SSID appear as one network. iOS connects
  to the stronger signal — not user-controllable. Effectively broken.

For multi-device deployments, assign unique names. A simple approach is to
append the last bytes of the MAC address:

```cpp
uint8_t mac[6];
esp_read_mac(mac, ESP_MAC_WIFI_STA);
char name[32];
snprintf(name, sizeof(name), "ESP32-%02X%02X", mac[4], mac[5]);
transport.setDeviceName(name);
transport.setSoftAP(name, "mypassword");
transport.begin();
```

This gives each device a stable, unique, human-readable name (e.g.,
"ESP32-A1B2") derived from hardware — no manual configuration needed.
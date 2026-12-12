# Changelog

All notable changes to ESP32PhoneDisplay are documented here.
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.0.0/).
Versioning follows [Semantic Versioning](https://semver.org/).

## [1.1.1] - 2026-12-12

### Fixed
- A sketch that used BLE and WiFi together (`DualTransport`, or `BleTransport` and `WiFiTransport` side by side) restarted as soon as a phone connected over WiFi: ESP-IDF aborts with "Should enable WiFi modem sleep when both WiFi and Bluetooth are enabled" and the 1.1.0 default keeps the WiFi radio awake while a phone is connected. `WiFiTransport` now keeps modem sleep on while the Bluetooth controller is active and prints a one-time message.

## [Unreleased]

### Added
- Connection-loss handling that is the same on BLE and WiFi: the phone resets to a blank display on every (re)connect and the sketch repaints from its own model in `onDisplayAvailable(true)`; `TOUCH_BEGIN` (`ts.begin`) sent last is the "display current" handshake.
- `BleTransport::dropLink(holdOffMs)` and `WiFiTransport::dropLink(holdOffMs)` — test aids that drop the link without walking away.
- `WiFiTransport::setPowerSaveWhileConnected(bool)`.
- `GFX_MAX_FRAME_BYTES` (4096, header included): enforced in `ESP32PhoneDisplay` for every transport; an oversize command is dropped with a `[GFX]` warning. Titles are limited to 128 characters.
- Examples: `BLE_TouchPaint3`, `WiFi_TouchPaint3` (repaint after reconnect, Serial/PRG test keys).

### Changed
- WiFi power save: modem sleep only while no phone is connected, radio awake while connected (modem sleep delayed pongs and touch by 100-300 ms and caused late pings).
- `WiFiTransport::send()` refuses a frame larger than its buffer instead of waiting forever.

### Fixed
- `BleTransport`: when the link is down the drain task discards queued bytes so `xStreamBufferReset()` on disconnect cannot be refused.
- Docs: removed the outdated WiFi ring-buffer / 8 KB description; README Quick Start now compiles (`onDisplayAvailable`, `fillScreen`); examples table matches the repository.
- Removed WiFi credentials from `BandwidthTest` (placeholders; history rewritten).

## [1.0.0] - 2026-04-30

Initial public release.

### Core
- `ESP32PhoneDisplay` — Adafruit GFX–compatible drawing API over any transport
- `ESP32PhoneDisplay_Compat` — drop-in replacement for Adafruit_TFTLCD
- `GraphicsTransport` — abstract base for custom transport implementations

### Transports
- `BleTransport` — NimBLE-based BLE transport with 8KB stream buffer and drain task
- `WiFiTransport` — AsyncTCP-based WiFi transport with ping/pong heartbeat and RTT stats
- `DualTransport` — simultaneous BLE + WiFi with automatic switching

### Touch
- `RemoteTouchScreen` — Adafruit_TouchScreen–compatible touch via iPhone back-channel
- 16-entry FIFO touch queue with overflow diagnostics
- Standard API (`getPoint`) and path API (`getQueuedPoint`) for drawing apps
- Configurable MOVE event throttle rate

### BLE
- Connection interval API — `setConnectionInterval()`, `updateConnectionInterval()`
- `connIntervalMs()` — query actual negotiated interval
- `onConnInterval()` — callback on interval change
- 1.5s deferred interval request (iOS settling time)
- `BackChannelParser::Stats` — cumulative diagnostic counters

### Examples
- `BLE_HelloWorld`, `BLE_TouchButtons`, `BLE_TouchPaint`, `BLE_Telemetry`
- `WiFi_HelloWorld`, `DualTransport_TouchPaint`, `BandwidthTest`
- `Breakout` — classic Breakout ported from Adafruit_TFTLCD (Enrique Albertos, public domain)
- `Breakout_II` — fixed 30fps Breakout with speed multiplier and brick flash state machine
- `CompatLayer`, `CustomTransport`, `SerialTest`

## [1.1.0] - 2026-12-05
### Added
- Initial release
- `ESP32PhoneDisplay` core graphics class — full Adafruit_GFX-compatible API
- `ESP32PhoneDisplay_Compat` — drop-in Adafruit_GFX subclass for zero-friction porting
- `GraphicsTransport` abstract base — implement your own transport (LoRa, serial, etc.)
- `BleTransport` — BLE transport using NimBLE-Arduino with stream buffer + drain task
- `WiFiTransport` — WiFi transport using AsyncTCP with ping/pong heartbeat
- `RemoteTouchScreen` — back-channel touch input compatible with Adafruit_TouchScreen API
- Binary command protocol — single compact command per GFX operation, no pixel decomposition
- Examples: BLE_HelloWorld, WiFi_HelloWorld, BLE_Telemetry, CompatLayer, CustomTransport

# Changelog

All notable changes to ESP32PhoneDisplay are documented here.
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.0.0/).
Versioning follows [Semantic Versioning](https://semver.org/).

## [Unreleased]

- `GfxClientTransport` (new): what `WiFiTransport` and the browser transport of ESP32WebDisplay present to the sketch and to `MultiTransport` is now one class, and each adds only its network code. `WiFiTransport` keeps its API. A buffer smaller than asked for, for want of memory, is now reported on `Serial`.
- Docs: a "Buffer size" section in the README.
- `GfxLog`: the outgoing buffer and its history, split out of `GfxClients` so that several sets of clients can share one (8 readers).
- `MultiTransport` offers its transports one shared log (`GraphicsTransport::shareLog`): each frame is written once, and a display joining one of them is painted from the history without the sketch redrawing the others. `WiFiTransport` takes it up, as does the browser transport of ESP32WebDisplay from the same version.
- `WiFiTransport` uses the same client code as browsers: a phone that connects or reconnects is painted from the history, also with what was drawn while no phone was there. Its buffer is 8 KB, or 16 KB with PSRAM (was 4 KB; `setBufferSize()`), `flush()` waits, for phones and browsers alike, until the fastest display has been handed what was drawn (browsers did not wait before). A display that takes nothing for 10 s is dropped (WiFi phones: was 5 s). Called from inside a callback, `flush()` sends what it can and does not wait. Up to four phones show the same picture (was one, newest wins); the sketch hears `onConnected` for the first and `onDisconnected` when the last one leaves.
- Screen readback (`readPixels`, `readChecksum`, `captureScreen`) works with browsers (ESP32WebDisplay).
- `displays()` lists the connected displays and `setReadSource()` chooses which one is read. A readback request goes to that display only; with none chosen, the longest connected visible one. A capture reads one display throughout and fails if it disconnects.
- Fix: with several browsers, a ping could be written inside a frame when one was behind.
- Fix: a message printed by another task could break a row of a screen capture, or cost it bytes on the S3's USB serial. Rows are now several short lines, each written when the port has room. Use the `capture2png.py` from the same version (capture format 2).
- Fix: `displays()` showed a browser's capabilities as unknown; each browser is now asked.
- Examples are grouped in folders by audience (start here, port a sketch, survive reconnects, showcase); test sketches moved to `extras/tests`. New example `Port_GraphicsTest`.
- Removed examples `BLE_TouchPaint2` and `DualTransport_TouchPaint` (see `BLE_TouchPaint3`, `Multi_TouchPaint3`) and `BLE_protocol_diagnostic`. The `DualTransport` class stays.
- Deprecated: `DualTransport` now gives a compiler warning; it will be removed in 2.0. Use `MultiTransport`.
- Docs: the `DualTransport` include is `<transport/DualTransport.h>`.
- Fix: `WiFiTransport.h` included `PingPong.h`, but the file is `Pingpong.h`; this fails to build where file names are case-sensitive (Linux).

Several displays on a plain ESP32 (no PSRAM): short of memory, `GfxClients` takes a smaller buffer, and asks the sketch to repaint for a newcomer instead of painting it from the history (and does the same for a font it cannot keep a copy of), where it would have restarted the board. Output goes out in 2 KB pieces, only when there is memory to send one; a further client is refused when memory is too low to take it.

Input switches to another display after 2 s without input (was 5 s); a finger held down still keeps it for 10 s.

`GfxClients`: everything a transport needs to serve several displays at once (shared buffer, join paint, slow or silent clients, input). `GfxInputOwner`: the rule for who has touch and keys, used by it and by `MultiTransport`.

`MultiTransport`: a finger the input owner holds still for 10 s no longer has its stroke ended and restarted by its own next move.

`GfxSharedBuffer`: one outgoing ring that several displays can read, for more than one browser at once (in progress).

`GfxHistory`: what a display that joins late needs to be painted (in progress).

`esp.py test ble` and `test all` take `--device` to run the app on a connected iPhone or iPad.

`BLE_SelfTest` over WiFi waits 5 seconds after the app connects before it starts.

### Added
- `extras/tools/esp.py`: build, flash, monitor and test any example, with the board detected from the chip on USB (`boards.json`). `run` and `build` without a name show a menu of examples. `test all` runs every hands-free test. See `extras/tools/README.md`.
- `BLE_SelfTest` can run over WiFi (`SELFTEST_WIFI`).
- Example `WiFi_DemoReel`: ports of `Breakout2`, Adafruit `graphicstest`, TFT_eSPI clock and meters, plus the Mandelbrot set, over WiFi, with Next and Hold toolbar buttons. WiFi details go in a `secrets.h` that git ignores.
- `docs/adafruit-gfx-compatibility.md`: which Adafruit_GFX functions work, which are missing, what differs, and the known problems in 1.3. `docs/plans/FullGfxPlan.md`: the plan for full compatibility in 1.4.

### Fixed
- `extras/hosttest`: `make test` failed on the first run of a fresh clone.
- Docs: the README listed `clear()`, which no longer exists, and said the web page does not draw fonts; `docs/porting.md` said the API is identical to Adafruit_GFX and had a landscape example with width and height swapped.

## [1.3.0] - 2026-12-22

### Added
- Pixel readback, so tests can check what the phone shows: `readChecksum(x, y, w, h, &crc)` and `readPixels(x, y, w, h, buf)` (`GFX_CMD_READ_CHECKSUM` 0x0C, `GFX_CMD_READ_PIXELS` 0x0D; answers `BC_CMD_PIXEL_CHECKSUM` 0xE4 and `BC_CMD_PIXEL_DATA` 0xE5). The phone answers from its picture at the `begin()` size, before scaling, after drawing everything sent before the request, so the pixels line up 1:1 with a `GFXcanvas16`. `pixelChecksum()` computes the same CRC-32 for a canvas or a buffer. Displays declare it with `GFX_CAP_READBACK` (bit 8). New optional virtual `GraphicsTransport::onPixelReply()` (BLE, WiFi, `MultiTransport`, `DualTransport`). The back-channel parser buffer grows from 16 to 512 bytes for the pixel frames.
- Example `BLE_SelfTest`: a regression test that draws seven pages (shapes, clipping, built-in text, GFXfonts, bitmaps, rotation 1 and 2) on the phone and into a `GFXcanvas16`, compares checksums, reads back the strips that differ and prints PASS or FAIL per page, with the first differing pixels.
- Fonts on the phone and in the browser: `setFont()` now works with any GFXfont, Adafruit's or one made with fontconvert. The first time a font is used on a connection the library sends it to the displays (`GFX_CMD_FONT_DEFINE` 0x5A, then `GFX_CMD_FONT_CHUNK` 0x5B pieces of up to 1 KB) and selects it by slot with `SET_FONT`. Nothing is built into the app or the web page, so no sketch grows; only fonts the sketch already includes are sent (FreeSans 9pt is about 1.8 KB, 24pt fonts about 8 KB). Fonts are sent again after a display reconnects or joins. Displays need `GFX_CAP_FONTS`; one that answers the version query without it gets no font commands.
- `GraphicsTransport::linkEpoch()`: changes when a display connects or joins (BLE, WiFi, `MultiTransport`, `DualTransport`). Custom transports need not implement it.
- `ESP32PhoneDisplay::fontFingerprint(font)`: CRC-32 that identifies a font by content (header, glyph table and bitmaps).
- Font cache: before sending a font, `setFont()` asks the displays whether they already keep it (`GFX_CMD_FONT_QUERY` 0x5C, answered by `BC_CMD_FONT_HAVE` 0xE6). An app with `GFX_CAP_FONT_CACHE` (bit 9) keeps every font it receives, by fingerprint, across connections and launches, so each font crosses the link once per phone. After a reconnect one question covers every font in use. Apps without the cache, and transports without a back channel, get fonts as before; an app that never answers costs one wait of `setFontAskTimeout()` (default 1000 ms) per connection.
- `ESP32PhoneDisplay::fontStats()`: fonts asked about, kept by the displays, sent, and bytes sent.
- `GraphicsTransport::onFontReply()`, `replySources()` and `sourceCaps()`, implemented by BLE, WiFi, `DualTransport` and `MultiTransport`. Custom transports need not implement them.
- Host tests in `extras/hosttest` (`make test`): every Adafruit font rebuilt byte for byte, cache misses and hits, and two phones on `MultiTransport`.
- Screen capture: `captureScreen(out, label, x, y, w, h)` reads the phone's picture back in bands of about 4 KB (no PSRAM needed) and prints it as `GFXCAP` text lines; `captureCanvas()` prints a `GFXcanvas16` the same way. `extras/tools/capture2png.py` (Python 3 only) turns a Serial log into PNG files and checks every row and the CRC; it can also read a serial port directly with pyserial. The END line says `CHANGED` if something drew during the capture.
- Example `BLE_ScreenCapture`: capture the whole screen or a rectangle from the toolbar or Serial.
- `BLE_SelfTest` prints captures of a failing page's differing area, from the phone and from the canvas (`CAPTURE_ON_FAIL`).
- Host test `readback_test`: checksums, pixels, refusals, timeouts and captures against a fake phone, then the captures through `capture2png.py` to PNG, checked pixel for pixel.

### Changed
- `SET_FONT` fontId is now 0 = built-in font or 1..8 = a sent font slot (was 1 for any font, which no display could draw). Bit 15 means "select without the 6-pixel baseline move" and is used when the library re-selects a font after a reconnect.

### Fixed
- Examples `BandwidthTest`, `CustomTransport` and `BLE_protocol_diagnostic` compile again: they still called `clear()` and `onSubscribed()`, which the library no longer has.
- `Multi_TftTouchPaint3` rebooted in a loop on an ESP32-S3: its `TftBoard.h` only had the DevKit V1 pins. It now has the S3 wiring too, the same file as the other TFT examples.
- `BLE_SelfTest` did not compile with ESP32 core 2.x, whose headers already define `FAIL`.
- Every example has a `pio_env` file that says `esp32s3tft`.
- `extras/hosttest/Makefile` failed on the first run after cloning Adafruit-GFX-Library, which now keeps its sources in `src/`.

## [1.2.0] - 2026-12-12

Never tagged or published in the Arduino Library Manager; everything here is part of 1.3.0.

### Added
- Connection-loss handling that is the same on BLE and WiFi: the phone resets to a blank display on every (re)connect and the sketch repaints from its own model in `onDisplayAvailable(true)`; `TOUCH_BEGIN` (`ts.begin`) sent last is the "display current" handshake.
- `BleTransport::dropLink(holdOffMs)` and `WiFiTransport::dropLink(holdOffMs)` — test aids that drop the link without walking away.
- `WiFiTransport::setPowerSaveWhileConnected(bool)`.
- `GFX_MAX_FRAME_BYTES` (4096, header included): enforced in `ESP32PhoneDisplay` for every transport; an oversize command is dropped with a `[GFX]` warning. Titles are limited to 128 characters.
- Examples: `BLE_TouchPaint3`, `WiFi_TouchPaint3` (repaint after reconnect, Serial/PRG test keys).
- Examples: `Multi_TouchPaint3` (BLE + WiFi through `MultiTransport`), `Multi_TftTouchPaint3` (plus a real TFT, ESP32RemoteTFT hardware).
- `MultiTransport` (stage 1 of the multi-display plan): drives up to 4 transports at once with the same picture (for example BLE + WiFi). Throttles to the slowest display; disconnects a display only if it accepts nothing for 2 s (`setStallTimeoutMs`). Aggregates `onConnected`, `onDisconnected`, `onDisplayAvailable`, `onRedrawRequest` (rate-limited). Example `Multi_TouchPaint3`. Input-owner rule follows in a later stage.
- `MultiTransport` input owner: touch and key events come only from the display that owns input; other displays' input is discarded (never queued). After 5 s of owner silence with no finger down, the next display to send input takes over and its first event is delivered. A stale or disconnected owner's open stroke is closed with a touch-up. `setInputIdleMs()` (0 = off), `inputOwner()`, `inputDiscarded()`.
- Link protocol level and capabilities: `GFX_CMD_VERSION_QUERY` (0x0B) and `BC_CMD_VERSION` (0xE3). `MultiTransport` asks each display when it becomes available and exposes `protocolLevel()` and `caps()` (the common set); `ESP32PhoneDisplay::protocolLevel()`, `displayCaps()`, `supports()`. Commands a display has said it cannot show are skipped with one warning. Displays that do not answer are treated as protocol 1.0 with nothing restricted, so existing sketches and apps are unchanged.
- WiFi power save never turns modem sleep off while Bluetooth is active (ESP-IDF aborts with "Should enable WiFi modem sleep when both WiFi and Bluetooth are enabled"). Affects any BLE + WiFi sketch (`MultiTransport`, `DualTransport`) with the 1.1.0 default of staying awake while a phone is connected.
- Real TFT next to the phones: `multi.add(tft)` (any `Adafruit_GFX` display). `ESP32PhoneDisplay` (and the compat layer) make every drawing call on the TFT as a plain Adafruit_GFX call as well as sending the frame; nothing is encoded, decoded or buffered for it. The TFT is always available (`onDisplayAvailable(false)` never fires, `true` fires once at start). Optional real touch panel: `multi.setLocalTouch(reader)`, polled from `RemoteTouchScreen` and subject to the same input-owner rule; `multi.localKey(k)` for a board button. `GraphicsTransport::localDisplay()` and `pollInput()` are new optional virtuals. Nothing changes for sketches without a TFT.
- `GraphicsTransport` base: `onConnected`, `onDisconnected`, `onKey`, `onRedrawRequest`, `onDisplayAvailable`, `txSpace()` and `disconnectClient()` as optional virtuals with do-nothing defaults. Existing transports and sketches are unchanged.

### Deprecated
- `DualTransport`: use `MultiTransport`. It keeps working unchanged.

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

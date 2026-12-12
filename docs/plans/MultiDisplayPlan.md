# Multiple displays — plan

Status: design agreed (2026-12-05). Stages 1, 1b and 2 built 2026-12-06/07 (host-tested; on-device testing pending). Updated 2026-12-07: protocol-level query added (stage 2), reconnect/resume moved to link protocol 1.1 (next sprint, see ProtocolV1_1Plan.md). Covers ESP32PhoneDisplay (core), ESP32WebDisplay and the RemoteGFX iPhone app (no app change in version 1).

## Status 2026-12-12: merged

PR #8 (ESP32PhoneDisplay) and PR #1 (ESP32WebDisplay) are merged to `main`, both at version 1.2.0. Stages 1 to 6 are built and have run on a board (ESP32RemoteTFT hardware: BLE phone, WiFi phone, browser and the TFT together), except the core example `Multi_TftTouchPaint3`, not yet run on a board. Older single-transport examples still work for Web and Phone. Not yet done: release tags `v1.2.0` on both repos; walking out of range; a long heap run. Next: link protocol 1.1 (`ProtocolV1_1Plan.md`), after the two iPhone app issues (`AppIssues.md`).

## Checkpoint 2026-12-10 (stage 4 and 5 rows updated 2026-12-11)

Branches `multi-stage1` (ESP32PhoneDisplay, PR #8) and `multi-hooks` (ESP32WebDisplay, PR #1) hold everything below. Nothing is merged to `main` and no release has been cut from them.

| Stage | State |
|---|---|
| 1 MultiTransport (fan-out, throttle to slowest, stall drop, aggregated events) | built; host-tested; **tested on a board: BLE + WiFi phone, BLE + browser, all three together start up and run** |
| 1b Web hooks (`txSpace`, `disconnectClient`, `onVersion`) | built; BLE + browser works |
| 2 Protocol level query (`VERSION_QUERY` 0x0B, `VERSION` 0xE3, caps) | built; web e2e passes; **not yet seen working on a board** (no `[Multi] display N: link protocol` line yet; a "version query sent" log line was added to find out why) |
| 3 Joins, leaves, repaint | **verified on a board 2026-12-12** (ESP32RemoteTFT hardware, all four displays up): forced drops of BLE, WiFi phone and browser (`b`, `f`, `w`, and the 6 s hold-offs) each reconnect and repaint (647 dots in about 340 ms) while the others carry on; no stall drops, no resync lines; input owner released when its display leaves. Not yet run: walking out of range, a long run for heap |
| 4 Input owner (5 s rule, ignore non-owner input) | built 2026-12-11; host-tested; **works on a board** (2026-12-11: TFT, BLE phone, WiFi phone and browser; takeover after 5 s) |
| 5 Real TFT (`multi.add(tft)`) | built 2026-12-11; host-tested against the real Adafruit_GFX; **works on a board** (2026-12-11, ESP32RemoteTFT hardware, `Web_Multi4_TftTouchPaint3`: WiFi phone, BLE phone, browser and the TFT stay in sync while drawing) |
| 6 Docs, example, retire DualTransport | built 2026-12-12: `Multi_TftTouchPaint3` (core), `DualTransport` marked deprecated (still works), README / `docs/transport.md` / CHANGELOG, versions set to 1.2.0 (web requires core >= 1.2). Not yet built on a board: `Multi_TftTouchPaint3` |
| Replaced-viewer rule (web): close code 4001, page stops reconnecting and says "Another browser took over the display - refresh to get it back" | built 2026-12-10; **works on a board** (2026-12-12: the old tab shows the message; refreshing takes the display back). A first "Take it back" button did not work (overlay ignored clicks) and was removed |

Found while testing on hardware (all fixed on the branches):
- **WiFi modem sleep off while BLE is on aborts the sketch** ("Should enable WiFi modem sleep when both WiFi and Bluetooth are enabled"). The 1.1.0 stay-awake default triggers it for any BLE + WiFi sketch, including `DualTransport`. Fixed with `GfxRadio.h` (core) and the same check in `WebTransport` (web). **Released 1.1.0 still has it**: consider a 1.1.1 patch.
- **False stall on WiFi**: `WiFiTransport` holds its lock during a whole flush, so the first `txSpace()` reported "no room" and the 2 s stall rule could cut a slow client. `txSpace()` is now lock-free and counts bytes already handed to TCP.
- Example folders pasted into `src/` (a stray `src/MultiDisplay`) break the build: use `git checkout <branch>`/`git pull`, not zips.

Open:
- Does the browser answer the version query on a board? (`version query sent` / `link protocol` lines.)
- Test: three displays together (`Web_Multi3_TouchPaint3`) with drops (`b`, `f`, `w`), and the 4001 take-over with two browsers.
- Try the input owner on a board (Serial `i` shows the owner), then stage 3 tests, then `TftSink`.
- Two WiFi phones, or two browsers: newest wins; web now stops the tug of war, the iPhone app over WiFi still reconnects automatically.
- 1.1.1 patch: decided against (2026-12-12): 1.2 replaces it. Merge the two PRs after the last tests, then tag v1.2.0 on both (versions and `depends` are already set).
- Link protocol 1.1 (acks, replay, resume) is the next sprint: `ProtocolV1_1Plan.md`.

## 1. Goal

One sketch drives up to **4 displays at the same time**: an iPhone over BLE, an iPhone over WiFi, a browser, and one real TFT. Every display shows the same picture at the same size. The sketch does not know how many displays exist; it draws as it does today.

## 2. Decisions so far

1. **All displays identical**: same content, same logical canvas size (the TFT's size). No per-display scaling or content.
2. **One connection per transport** (BLE, WiFi, Web) plus one physical TFT. "4 displays" means 4 transports, not 4 clients on one transport.
3. **BLE unchanged in version 1.** A phone that connects over BLE keeps the link until it disconnects or the link is lost; no second BLE phone can take it over, no extra advertising, no BLE code change.
4. **WiFi and Web keep "newest wins"** (a new connection closes the previous one on the same transport). Two clients of the same kind therefore contend; documented as "one display per transport kind".
5. **ESP is master; the app owns the picture.** The library stores nothing. A display that joins, or reconnects, is blank and gets the whole picture from the sketch's normal repaint (`onDisplayAvailable(true)` then `paintAll()` as in TouchPaint3).
6. **Version 1 repaints every display on any join** (the repaint stream is simply sent to all). Existing displays flash once; a BLE phone redraws for about 3 s at a full TouchPaint ring. Accepted. Targeted repaint is a later optimisation.
7. **Input does not need to be simultaneous.** One display owns input; input from any other display is ignored (discarded, not buffered). After the owner is silent for 5 s (configurable) ownership is released, and the first display to send input becomes the owner. Ownership never changes while the owner has a finger down.
8. **`DualTransport` is replaced** by `MultiTransport` (BLE + WiFi becomes two entries). It is marked deprecated, not deleted.
9. **Flow control: throttle to the slowest display; drop a display only if it makes no progress.** Each transport's buffer absorbs normal drawing, so small draws never wait. Only a full buffer slows the sketch (as it does today with one display), and a display that accepts nothing for the stall limit (default 2 s) is disconnected and repainted when it returns. A slow but working display is never dropped.
10. **Backward compatible: a sketch that uses one transport sees no change.** `BleTransport`, `WiFiTransport` and `WebTransport` used directly keep their current API, behaviour and callbacks (`onConnected`, `onDisconnected`, `onDisplayAvailable`, `onRedrawRequest`, `onKey`, `onTouch`). Moving the callbacks to the base class only adds virtual defaults and must not change any existing signature. The new `setStallTimeoutMs()` is opt-in: with no `MultiTransport`, each transport keeps its own current timeouts. Stage 1 tests run every existing example unmodified and compare behaviour with v1.1.0.
11. **Protocol level and capabilities.** The ESP asks every display what it supports, as part of begin. Current behaviour is **link protocol 1.0** and stays the default. A device that does not answer is treated as 1.0 with the baseline features. The library only uses features the displays declare. With several displays, the sketch sees the common denominator (what every available display supports).
12. **Reconnect and resume are NOT part of this sprint.** In this sprint a joining or reconnecting display is blank and the sketch repaints, exactly as today (decisions 5 and 6). The acked ping/pong, replay log and resume belong to **link protocol 1.1**, planned separately (`ProtocolV1_1Plan.md`) for the next sprint. Nothing built here may make that harder: offsets and acks are not touched, and the protocol-level query is the first step toward 1.1.

## 3. Design

### 3.1 MultiTransport
- A `GraphicsTransport` that holds up to 4 entries: any `GraphicsTransport` (BLE, WiFi, Web, `TftSink`). Core never includes web code; the web library plugs in through the interface.
- `send(frame)` hands the whole frame to every connected entry (frames stay atomic: one `send()` each, never continue after a partial frame).
- `canSend()` = at least one entry connected.
- Aggregated events: `onDisplayAvailable(true)` when any display becomes available or reconnects; `false` when the last one leaves. Same for connected/disconnected. Redraw request from any display triggers one repaint, rate-limited so two displays cannot ping-pong.
- Sketch code is unchanged: `ESP32PhoneDisplay display(multi); RemoteTouchScreen ts(multi);`

### 3.2 Flow control: throttle to the slowest, drop only on no progress
Buffers today: BLE 8 KB stream buffer (drained at about 17 KB/s), WiFi 4 KB, Web 24 KB. `send()` returns at once while there is room, so ordinary drawing (a few hundred bytes to a few KB per update) is never slowed. Only a draw bigger than the free buffer waits, until the slowest display has drained enough. That is today's behaviour with one display, and with several displays the slowest sets the pace; every display sees the same frames in the same order.

- **Fan-out:** `MultiTransport::send()` hands the frame to each connected entry in turn. If an entry's buffer is full its `send()` waits for room (throttle). No new timing rule is added for slow-but-working displays.
- **Drop rule (no progress):** an entry that accepts no bytes for the **stall limit (default 2 s)** is disconnected; the sketch is unblocked, the other displays carry on, and the dropped display reconnects and gets a repaint. Existing limits differ per transport: WiFi drops after 5 s without progress, Web after 10 s, BLE only through the link's supervision timeout (about 2 s, then the buffer is reset). A frozen browser tab could therefore freeze a BLE phone's updates for 10 s. So the stall limit lives in `MultiTransport` (`setStallTimeoutMs`), which checks each entry's free buffer space (`txSpace()`, non-blocking) before every `send()` and never lets a transport's own blocking `send()` run longer than that.
- **Dropping from outside:** a common `disconnectClient()` on the transports (WiFi and Web `dropClient`, BLE `dropLink` exist in some form) so a stalled entry can be cut without waiting for its own timer.
- If measurement shows sequential `send()` is too slow with a slow entry, add a per-entry queue plus drain task (as BLE already has). Decide in stage 1.

### 3.3 Callbacks and the interface
`GraphicsTransport` currently has only `send/canSend/flush/reset/onTouch`. `onConnected`, `onDisconnected`, `onDisplayAvailable`, `onRedrawRequest`, `onKey` exist on each transport class, not on the base. `MultiTransport` needs them on the base (virtual with empty defaults, so existing custom transports still compile). Decide the exact shape in stage 1; keep the old per-transport calls working.

### 3.4 Input owner
- One owner at a time (an entry, or the TFT touch panel). With no owner, nobody owns input.
- **Input from a non-owner is discarded, never buffered or queued.** It is dropped on arrival and does not reach the sketch, now or later. No touch, key or button press waits for its turn.
- The owner keeps input while it keeps sending. After **5 s (configurable) with no input from the owner and no touch down**, ownership is released and nothing is pending: every input buffer is empty.
- **The first display to send input after release becomes the new owner**, and its input goes through from that event on (that first event is not lost). A touch-down on a non-owner within the 5 s is not carried over; the user must touch again after release.
- Ownership never changes while the owner has a finger down. If a stroke is still open at takeover or disconnect, the sketch is sent a touch-up so no stroke sticks.
- Owner disconnect releases ownership immediately.
- Keys and buttons follow the same rule (the sketch can ask who owns input).
- TOUCH_BEGIN is sent once by the sketch at the end of its repaint, to all displays.

### 3.5 Real TFT (revised 2026-12-11)
The TFT is a real `Adafruit_GFX` display, so it needs no decoder, mapping, redraw or buffer: `multi.add(tft)` is the only call the sketch makes, and `ESP32PhoneDisplay` makes every drawing call on the TFT as a plain Adafruit_GFX call in addition to sending the frame to the phones. (The first idea, a `TftSink` transport that decodes the byte stream, was dropped.)
- The sketch sets the TFT up itself (`tft.begin()`, rotation) and passes its size to `display.begin(w, h)`; a mismatch is reported once.
- Always present: `onDisplayAvailable(false)` never fires while it is attached; `true` fires once at start so the sketch paints it. A phone joining makes the sketch repaint, which also redraws the TFT (decision 6).
- Calls run in the sketch task and take as long as the TFT needs (a slow TFT slows the sketch, as without any phone). Real fonts (`setFont`) work on the TFT even where phones lack them.
- Known difference: `drawGrayscaleBitmap` is the real Adafruit call (the gray value is used as a colour); phones show a gray ramp (documented in bitmap-protocol.md).
- Touch panel: `multi.setLocalTouch(reader)`; polled from `RemoteTouchScreen`; follows the input-owner rule ("display TFT"). `multi.localKey(k)` for a board button.

### 3.6 Protocol level and capabilities (new)
Needed because the displays differ: the TFT decoder, a browser and the iPhone app will not all support the same features (custom fonts and UTF-8, issues #5 and #6, are not in 1.0 at all), and 1.1 will add acks and resume.

- **Query:** a new ESP-to-display command (`GFX_CMD_VERSION_QUERY`, code assigned from the free range when built) with no payload. The library sends it itself when a display becomes available, before the sketch's repaint, so no sketch change is needed.
- **Reply:** a new back-channel command (`BC_CMD_VERSION`) carrying: protocol major and minor (1.0 now, 1.1 later), a 32-bit capability bit set, and the canvas size the display prefers (reserved, not used yet). Capability bits, first set: bitmaps (1-bit, RGB565, mask, gray), touch, keys/buttons, title, and reserved bits for custom fonts, UTF-8, acked stream/resume (1.1).
- **No reply = a 1.0 device with unknown features.** Nothing is restricted and frames go out as today (so a display that cannot answer never loses a feature). Old apps and old web pages must ignore the unknown command. The browser page counts unknown commands and ignores them, and the iPhone app ignores unknown commands too (confirmed 2026-12-07). The ESP never waits for the reply: it repaints at once and the reply only adds knowledge. The query goes out from the sketch task at the next `send()`/`flush()`, before the repaint, not from the network callback.
- **Per display and combined.** `MultiTransport` stores each entry's level and capabilities. `transport.protocolLevel()` and `transport.caps()` return the lowest level and the bits **every available display** has. With one display they are that display's own values.
- **Using it:** the library only emits a capability-gated command if the combined set has the bit; otherwise it is dropped with a one-time `[GFX]` warning (setFont, for example, falls back to the built-in font). Level 1.0 behaviour is unchanged for sketches that use nothing new. The sketch can read `caps()` to adapt.
- **TftSink** declares exactly what its decoder supports; a TFT with less than the phone limits the whole set until the sketch avoids those features.
- **Changing set:** the combined level is recomputed on every join and leave.
- **Compatibility:** an ESP library that sends the query to a 1.0 app that does not know it must cause no visible effect and no error. A 1.0 ESP library with a new app: the app never receives the query, so it must behave as 1.0.

## 4. Stages

Each stage ships on its own and can be the last one.

### Stage 1 — MultiTransport skeleton (no new hardware)
- Interface change (callbacks on the base), `MultiTransport` with fan-out, aggregated events, `txSpace()` and `disconnectClient()` on the transports; `setStallTimeoutMs()` on `MultiTransport` (default 2 s).
- **Tests:** one entry only behaves exactly like today (run TouchPaint3 over BLE, WiFi and Web through `MultiTransport`); WiFi + Web together draw identically; a stalled entry (hold its TCP window, or freeze a browser tab) blocks the sketch for no longer than the stall limit and is then dropped while the other display carries on; a slow but draining display is throttled, never dropped; small draws never wait; old sketches (no MultiTransport) unchanged.
- **Exit:** two displays live; measured send time for small and large draws with and without a slow entry; stall limit confirmed from data.

### Stage 1b — Web library hooks
- `WebTransport` gets the same base-class hooks (`txSpace()`, `disconnectClient()`, base callbacks) so the browser can be an entry in `MultiTransport`.
- **Tests:** browser alone through `MultiTransport` behaves like today; BLE or WiFi plus browser draw the same picture; stall rule with a frozen tab.

### Stage 2 — Protocol level query (link protocol 1.0 + capabilities)
- Add `GFX_CMD_VERSION_QUERY` / `BC_CMD_VERSION`; the library sends the query when a display becomes available and stores the reply per entry; `MultiTransport::protocolLevel()` and `caps()`; gated-command check and one-time warning; document in `protocol.md` as protocol 1.0 plus capability bits.
- Answer in the browser page first (we own both ends and the e2e test), then the iPhone app, then `TftSink` (stage 5).
- **Tests:** web page answers and the ESP logs level and capabilities; old page (no answer) treated as 1.0; old app ignores the query; two displays with different capabilities give the common denominator; a display that leaves raises it again; no change for sketches that do not use gated features.
- **Exit:** the ESP knows what each display supports; nothing else changes.

### Stage 3 — Joins, leaves and repaint
- Repaint-all on any join; `false` only when the last display leaves; redraw rate limit.
- **Tests (TouchPaint3 through MultiTransport):** BLE phone connected, browser joins: both show the full picture; browser leaves; WiFi phone joins; phone Disconnect and reconnect; `dropLink()` on each transport in turn while the others stay up; no `[GFXBuf] resync`.
- **Exit:** picture identical on every display after any sequence of joins and leaves.

### Stage 4 — Input owner
- Owner rule, synthetic touch-up on takeover, release on disconnect, idle time configurable.
- **Tests:** owner paints, second display touches within 5 s (ignored and not replayed later), after 5 s (first event takes over and is delivered, no stuck stroke); nothing from the ignored touches arrives after takeover; owner mid-stroke never loses input; owner disconnects, other takes over at once; keys follow the same rule.
- **Exit:** two people can use the display one after the other with no stuck state.

### Stage 5 — Real TFT (revised 2026-12-11)
- `multi.add(tft)`: forwarding of the Adafruit_GFX calls, announce once, never unavailable, `setLocalTouch`, `localKey`. Built 2026-12-11; host-tested (pixels identical to direct calls, touch owner rule); not yet tried on a board.
- **Tests:** HelloWorld, TouchPaint3, Breakout and the bitmap examples on the TFT match the phone and the browser (compare with the browser's pixel reference); touch on the TFT draws; takeover between TFT and a phone.
- **Exit:** the TFT is a normal display in the set.

### Stage 6 — Docs, example, retire DualTransport
- `Multi_TouchPaint3` example; README section; `DualTransport` marked deprecated and its README text replaced; CHANGELOG; release notes.

### Next sprint: link protocol 1.1 (see ProtocolV1_1Plan.md)
- Acked ping/pong (the integer echoed is the byte offset of the stream), ack window as flow control, replay log, resume after reconnect so a display is not blanked, per-display positions in `MultiTransport`. Requires phone and web app changes and the level query from stage 2 to negotiate.

### Later (not in version 1)
- Targeted repaint (opt-in `display.repaintFor(mask)`), so existing displays do not flash. Mostly unnecessary once 1.1 resume exists.
- `LINK_REPLACED` frame and BLE newest-wins (keep advertising, allow a short second connection), so a replaced app does not fight to reconnect.
- More than one client per transport (a `ClientSet` helper with per-client queues).
- Per-display link health (LinkMonitor per entry) after the link-health plan stages 2–4.

## 5. Test matrix (after stages 3, 4, 5)

| Scenario | BLE | WiFi | Web | TFT |
|---|---|---|---|---|
| Alone through MultiTransport (same as today) | | | | |
| Joins while another display is live | | | | |
| Leaves while others are live | | | | |
| Forced drop (`dropLink`) while others are live | | | | |
| Walk out of range and back (BLE, WiFi) | | | | |
| Touch / key as owner | | | | |
| Touch from non-owner within 5 s / after 5 s | | | | |
| Owner disconnects mid-stroke | | | | |
| Two of the same kind (newest wins; documented contention) | | | | |

Pass criteria for every row: no `[GFXBuf] resync`, no stuck finger, no restart of the sketch, every display correct after recovery.

## 6. Risks

- **BLE and WiFi share one radio.** Throughput drops when both are active (README measures about 5500 vs 3500 B/s). The BLE display (about 17 KB/s) is the slowest on bitmap-heavy screens, so those screens throttle every display to BLE speed (by design, decision 9). Measure in stage 1.
- **Repaint-all is visible.** A BLE phone redraws for about 3 s whenever another display joins. Accepted for version 1.
- **Two clients of one kind contend** (newest wins, an auto-reconnecting client takes it back). Documented; fixed later by `LINK_REPLACED`.
- **Memory** with 4 transports, buffers and the TFT decoder. Check heap on the Heltec V3 in stage 1 and 5.
- **Thread context.** Transport callbacks run in network tasks; the sketch must still only set flags there and draw in `loop()`. Document, and keep aggregated callbacks on the same rule.
- **TftSink fidelity.** The decoder must match the real `Adafruit_GFX` behaviour (the browser renderer already is pixel-exact against it; reuse its test vectors).

## 7. Open questions

- Exact shape of the callback interface on `GraphicsTransport` (virtual defaults, or a small `DisplayEvents` struct).
- Stall limit default (2 s) after measurement; whether BLE needs its own value.
- Whether keys should always bypass the owner rule (probably not).
- Whether the TFT is always "present" (never disconnects) for the purpose of `onDisplayAvailable(false)`.
- Idle time default (5 s) after trying it with two people.
- ~~Protocol-level reply layout~~ Built: major(1) minor(1) reserved(2) caps(4 LE); bits 0-7 defined (see `docs/protocol.md`); preferred canvas size left out (reserved bytes).
- ~~Does the shipped iPhone app ignore an unknown ESP-to-phone command cleanly?~~ Confirmed 2026-12-07: the iPhone app ignores unknown and undefined commands (forward compatibility), and the web page counts and ignores them. The level query is safe to send to 1.0 displays.
- Whether a capability the TFT lacks should block the feature for every display, or only be dropped for the TFT.

- Found 2026-12-11 (app, not firmware): the iPhone app crashes when switching between WiFi and BLE without disconnecting first. See `AppIssues.md`.

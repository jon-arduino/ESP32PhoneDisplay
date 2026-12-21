# Fonts, pixel readback and screen capture (plan)

Status: 2026-12-21. Library and app code written, host-tested, **not yet run on a board or a real
iPhone**. Nothing merged.

## 1. What is done

| Piece | Library | App (RemoteGFX) | State |
|---|---|---|---|
| GFXfonts sent by the ESP, font cache by fingerprint | PR #11 `font-upload` | PR #4 `font-upload` | Host tests pass; app builds in the Simulator |
| Pixel readback (`readChecksum`, `readPixels`), `BLE_SelfTest` | PR #12 (on #11) | PR #5 (on #4) | Host tests pass; app builds in the Simulator |
| Screen capture to PNG (`captureScreen`, `captureCanvas`, `capture2png.py`), `BLE_ScreenCapture`, readback host tests | PR #13 (on #12) | nothing needed | Host tests pass, PNGs checked pixel for pixel |

The app ships with no font data (GPL FreeFont and Tiny3x3a licences). Each font crosses the link
once per phone; after that a reconnect costs one `FONT_QUERY`.

## 2. What is left

1. **ESP32 build.** No example has been compiled for ESP32 yet. Build `BLE_TftFontTest`,
   `BLE_SelfTest`, `BLE_ScreenCapture`, and for regressions `BLE_HelloWorld`,
   `Multi_TftTouchPaint3` and `WiFi_HelloWorld`.
2. **Board and iPhone runs** (section 4). The iOS Simulator has no Bluetooth, so these need a real
   iPhone with the PR #5 build.
3. **Web page (ESP32WebDisplay).** Does not draw sent fonts and has no readback. With
   `MultiTransport`, `caps()` is what every display shares, so a browser that answers without
   `GFX_CAP_FONTS` turns fonts off for the phone too. Either add fonts to the page, or make
   `MultiTransport` send font commands per display. Separate task.
4. **Plain `BleTransport` (no `MultiTransport`).** No version query, so `supports()` is true for any
   app: an old app costs one `setFontAskTimeout()` wait per connection, and a readback or capture
   waits for its timeout instead of being refused at once. Acceptable; documented.
5. **Release.** After the board runs: bump the library to 1.3.0 (`library.properties`, CHANGELOG
   date), tag, and ship the app update. Old apps keep working with the new library (built-in font,
   no readback), and the new app works with old sketches.

## 3. Merge order

1. App PR #4 and library PR #11 (fonts). Either can go first; they only work together.
2. App PR #5 and library PR #12 (readback). After #11 merges and `font-upload` is deleted, GitHub
   retargets #12 to `main`.
3. Library PR #13 (capture). Retargets to `main` after #12.

## 4. Board tests

Use the ESP32-S3 TFT board (with PSRAM) and the real iPhone with the app built from PR #5.
Save Serial output for each run (`pio device monitor | tee run.log`).

1. **Fonts, first time** (`BLE_TftFontTest`, fresh app install): all 9 pages look the same on the
   TFT and the phone. Page 9 says every font was sent. Serial shows `sent` > 0, `kept` 0.
2. **Font cache**: reset the ESP and reconnect. Page 9: the boot font is sent (it changes on every
   reset), every other font is kept. Then kill and relaunch the app: same result, 0 font bytes
   apart from the boot font.
3. **Reconnect mid-page**: turn Bluetooth off and on on the phone while a font page shows. Text
   printed after the reconnect is still in the right font, with no 6-pixel jump.
4. **Self test** (`BLE_SelfTest`): all 7 pages PASS. Run once on a board without PSRAM too
   (falls back to 240x180 or 160x120; Serial says which). On any FAIL, run
   `python3 extras/tools/capture2png.py run.log --scale 4` and attach `pN-phone.png` and
   `pN-expected.png` to the issue.
5. **Capture** (`BLE_ScreenCapture`): send `c`, then `r`, then `s`. `capture2png.py run.log --scale 2`
   prints OK for both and the PNG matches the phone. Try `--port` with pyserial, and
   `SERIAL_BAUD 921600`.
6. **Capture failures**: start `c` and turn Bluetooth off halfway. The sketch prints
   `[Capture] FAILED`, the END line says FAILED, and the script writes the rows that arrived with
   the rest in magenta.
7. **Old app** (App Store build): fonts show in the built-in font, `BLE_SelfTest` says
   "no pixel readback", and `BLE_ScreenCapture` refuses at once.
8. **Regression**: `Multi_TftTouchPaint3` with the phone and a browser together still draws and
   takes touch from both.

## 5. Host tests

`cd extras/hosttest && make test` (Linux or macOS). Runs the font tests, the readback and capture
tests, then turns the captures into PNGs with `capture2png.py` and checks every pixel.

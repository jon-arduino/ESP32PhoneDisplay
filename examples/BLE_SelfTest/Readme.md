# BLE_SelfTest

A regression test that checks the phone's picture by itself, with no one looking at the screen.

Every page is drawn on the iPhone over BLE and, at the same time, into a `GFXcanvas16` in the
ESP's memory, which Adafruit_GFX draws exactly as a real TFT would. After each page the sketch
asks the phone for a checksum of its picture and compares it with the canvas. When they differ it
reads back the strips of 8 rows that differ and prints the differing pixels.

Pages:

1. Shapes: rectangles, fast lines, lines in 16 directions, circles, round rectangles, triangles, pixels
2. Clipping: shapes that run off every edge
3. Text in the built-in font: sizes 1 to 3, background colour, wrapping, CP437 characters, `println`
4. GFXfonts sent by the ESP (FreeSans 9pt, FreeMonoBold 12pt, TomThumb), size 2, baseline moves
5. Bitmaps: 1-bit with and without background, RGB565, partly off screen
6. Rotation 1
7. Rotation 2

## Hardware

Any ESP32 board with BLE. No TFT is needed.

The canvas takes 2 bytes per pixel. With PSRAM the test runs at 320x240 (150 KB). Without it, the
sketch falls back to 240x180 or 160x120 so the canvas fits in internal RAM next to the BLE stack.
Serial says which size it used.

## How to run

From the repository folder, `extras/tools/esp.py test ble` builds, flashes and reads the result.
`extras/tools/esp.py test wifi` does the same over WiFi with the iOS Simulator (Mac only; the sketch
is built with `SELFTEST_WIFI`, and WiFi details come from `~/.esp_wifi_credentials`).

By hand:

1. Flash the sketch and open the Serial Monitor at 115200.
2. In the RemoteGFX app, tap **Bluetooth** and connect to **SelfTest**.
3. The test runs once when the phone connects. Tap **Run** in the toolbar, or send `r`, to run it
   again; send `1` to `7` to run one page.

Serial output looks like this:

```
[SelfTest] 1 Shapes     PASS   (40 ms)
[SelfTest] 2 Clipping   FAIL   12 pixels differ, inside x 0..3, y 100..130 (900 ms)
             (0,100) phone 0x0000, expected 0x07FF
[SelfTest] 6 passed, 1 failed, 0 errors
```

When a page fails, the sketch also prints the area that differs, with a 4-pixel margin, once as
the phone shows it and once as the canvas expected it. Save the Serial output and run

```
python3 extras/tools/capture2png.py log.txt --scale 4
```

to get `p2-phone.png` and `p2-expected.png` side by side for a bug report. Set
`CAPTURE_ON_FAIL` to 0 at the top of the sketch to turn this off. For a whole-screen picture at
any time, see the `BLE_ScreenCapture` example.

The phone shows the same summary at the end. A page that reports ERROR got no answer from the
phone: the app is too old to have pixel readback, or the link dropped.

## Adding a page

Write a function that draws with `display`, using `display.width()` and `display.height()`, and
add it to `PAGES[]`. Every drawing call goes to the canvas too, so nothing else is needed.
Avoid `invertDisplay()` (the phone inverts its colours, the canvas does not) and
`drawGrayscaleBitmap()` (the phone shows a true gray ramp, Adafruit_GFX does not).

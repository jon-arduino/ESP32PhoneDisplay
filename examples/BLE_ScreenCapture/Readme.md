# BLE_ScreenCapture

Saves what the phone shows as a PNG file, for bug reports and documentation.

The sketch draws a sample page on the iPhone. When you ask, `captureScreen()` reads the phone's
picture back over BLE a few rows at a time and prints it to Serial as text lines that start with
`GFXCAP`. The script `extras/tools/capture2png.py` turns those lines into a PNG. It needs only
Python 3.

The PNG is the phone's own picture at the size given to `begin()`, pixel for pixel, before the app
scales it up for the iPhone screen. That is what a TFT of the same size would show.

## Hardware

Any ESP32 board with BLE. No TFT and no PSRAM are needed: the capture uses about 4 KB of RAM
whatever the screen size.

## How to run

1. Flash the sketch and open the Serial Monitor at 115200.
2. In the RemoteGFX app, tap **Bluetooth** and connect to **ScreenCapture**.
3. Tap **Capture** in the toolbar, or send `c` for the whole screen or `r` for the 80 x 60 box in
   the middle. `s` prints only the screen's checksum, `d` draws the page again.
4. Save the Serial output to a file (copy it from the Serial Monitor, or
   `pio device monitor | tee log.txt`), then:

   ```
   python3 extras/tools/capture2png.py log.txt --scale 2
   ```

   This writes `screen-1.png` (or `box-1.png`) and prints `OK` when every row arrived and the
   checksum matches. Other lines in the log are skipped.

   Or let the script read the board itself, with the Serial Monitor closed (needs `pyserial`):

   ```
   python3 extras/tools/capture2png.py --port /dev/ttyUSB0 --scale 2
   ```

A 240 x 320 capture takes a few seconds over BLE plus about 13 s of Serial at 115200 baud. Set
`SERIAL_BAUD` to 921600 to make it much faster, if your board and monitor take it.

## In your own sketch

```cpp
display.captureScreen(Serial);                          // whole screen, screen.png
display.captureScreen(Serial, "menu");                  // menu.png
display.captureScreen(Serial, "button", 10, 40, 64, 32); // one rectangle
ESP32PhoneDisplay::captureCanvas(Serial, canvas, "expected"); // a GFXcanvas16, same format
```

`captureScreen()` returns false when the phone can't be read: an app without pixel readback, no
phone connected, or no answer in time. If something draws while the capture runs, the END line
says `CHANGED` and the script mentions it.

Call it from `loop()`, never from a transport callback.

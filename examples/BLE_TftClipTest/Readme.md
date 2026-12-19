# BLE_TftClipTest

Checks that the RemoteGFX app clips shapes that run off the screen the way a
real TFT does, instead of skipping the whole command.

Every page is drawn on the 320x480 TFT of the ESP32RemoteTFT hardware and on
the iPhone over BLE at the same time, so you can hold them side by side and
look for differences. Each page also says in the middle what you should see.

1. Lines (one end off, both ends off and crossing, both ends off and not crossing)
2. Fast horizontal and vertical lines
3. Filled and outlined rects over each corner and edge
4. Round rects, filled and outlined
5. Circles centred on edges and corners, plus huge circles
6. Triangles with a vertex far off screen
7. Size 1, 2 and 3 text off every edge, with and without background
8. Descenders (g j p q y) and text background height
9. Mono and RGB bitmaps over the edges
10–12. A mixed page in rotations 1, 2 and 3

## Hardware

ST7796S 320x480 TFT with FT6336U touch, on an ESP32-S3 (N16R8) or an ESP32
DevKit V1. `TftBoard.h` is the same file as ESP32WebDisplay's remote_GFX_Demo:
it picks the S3 wiring automatically on an S3 board (SCK 18, MOSI 8, LCD_RS 9,
LCD_RST 10, LCD_CS 11, backlight 17, touch SDA 6, SCL 15, RST 7) and the DevKit
wiring otherwise. Without a TFT the sketch still runs on the phone alone.

For PlatformIO on the S3, use a board with 16 MB flash and octal PSRAM, for
example `board = esp32-s3-devkitc-1` with `board_build.arduino.memory_type = qio_opi`,
`board_upload.flash_size = 16MB`, `board_build.partitions = default_16MB.csv`.

## How to run

1. Flash to the board (`pio_env` picks the `esp32s3tft` environment).
2. In the RemoteGFX app, tap **Bluetooth** and connect to **ClipTest**.
3. Step through the pages with **Prev** / **Next** in the phone toolbar,
   the **BOOT** button (next), or `n` / `p` / `r` in the Serial Monitor.

A shape that is missing on the phone, stops short of the edge, or looks
different from the TFT means the app skipped or mis-clipped that command.
With an app build older than the clipping fix, pages 1–4, 6 and 7 show most
shapes missing on the phone, and page 8 shows cut-off descenders.

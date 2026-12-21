# BLE_TftFontTest

Checks that text in GFXfonts looks the same on the phone as on a real TFT.

`setFont()` sends each font from the ESP to the phone; nothing is built into the app. The app
keeps every font it receives, across launches, so the first time a font is used on a connection
the library only asks whether the phone has it, and sends it only if not. Every page is drawn on the 320x480 TFT of the
ESP32RemoteTFT hardware and on the iPhone over BLE at the same time, so you can hold them
side by side. Each page says at the bottom what you should see.

1. FreeSans 9, 12, 18 and 24pt, with each line's baseline marked
2. Mono, Sans and Serif in bold, oblique and italic
3. Text size 2, wrapping, and a background colour that must not show
4. Baseline rules: built-in font to a GFXfont and back, and `println`
5. Tiny fonts (Org_01, Picopixel, TomThumb), and TomThumb at size 3
6. A made-up font that is not Adafruit's (`CustomDigits.h`, digits only)
7. Eleven fonts on one page, more than the 8 font slots, so fonts get sent again
8. Rotation 1
9. Font cache: says for each font whether it was sent (a miss) or kept by the app (a hit). The
   boot font changes a few pixels at the foot of its 9 on every reset, so it is always a miss
   right after a reset. Reconnect, or quit and reopen the app, and press `r`: all three are hits.

## Hardware

Same as `BLE_TftClipTest`: ST7796S 320x480 TFT on an ESP32-S3 (N16R8) or ESP32 DevKit V1,
wiring picked in `TftBoard.h`. Without a TFT the sketch runs on the phone alone.

## How to run

1. Flash to the board (`pio_env` picks the `esp32s3tft` environment).
2. In the RemoteGFX app, tap **Bluetooth** and connect to **FontTest**.
3. Step through the pages with **Prev** / **Next**, the **BOOT** button, or `n` / `p` / `r`
   in the Serial Monitor.

Serial prints how long each page took to draw, how many fonts were sent (and their bytes),
how many the phone already kept, and how many questions were asked. On a new install every
font is sent once (about 1.8 KB for FreeSans 9pt, about 8 KB for a 24pt font). After that,
reconnecting or reopening the app sends no font data, only one short question.

An app with fonts but without the cache gets every font on each connection, after one wait of
up to a second for an answer it never sends. An app without font support shows every page in
the built-in font.

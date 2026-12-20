# BLE_TftFontTest

Checks that text in GFXfonts looks the same on the phone as on a real TFT.

`setFont()` sends each font from the ESP to the phone the first time it is used on a
connection; nothing is built into the app. Every page is drawn on the 320x480 TFT of the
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

## Hardware

Same as `BLE_TftClipTest`: ST7796S 320x480 TFT on an ESP32-S3 (N16R8) or ESP32 DevKit V1,
wiring picked in `TftBoard.h`. Without a TFT the sketch runs on the phone alone.

## How to run

1. Flash to the board (`pio_env` picks the `esp32s3tft` environment).
2. In the RemoteGFX app, tap **Bluetooth** and connect to **FontTest**.
3. Step through the pages with **Prev** / **Next**, the **BOOT** button, or `n` / `p` / `r`
   in the Serial Monitor.

Serial prints how long each page took to draw. The first time a page uses a font, that time
includes sending the font, so it shows the cost over BLE (about 1.8 KB for FreeSans 9pt,
about 8 KB for a 24pt font). Disconnect and reconnect the phone to see the fonts sent again.

An app without font support shows every page in the built-in font.

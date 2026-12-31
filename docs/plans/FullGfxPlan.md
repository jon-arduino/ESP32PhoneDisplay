# Plan: full Adafruit_GFX compatibility (a future release)

**Goal:** every public Adafruit_GFX function works on `ESP32PhoneDisplay`, on the iPhone, in the browser
and on an attached TFT, with the same pixels.

**Rule:** the display does the drawing. A shape crosses the link as one short command, never as lines or
pixels. Where a function is exactly one or two commands that already exist, use those.

Status today: [adafruit-gfx-compatibility.md](../adafruit-gfx-compatibility.md).

## 1. Fixes in the library
- `getTextBounds`: wrap at the rotated width, and use Adafruit's wrap test for custom fonts.
- `ESP32PhoneDisplay_Compat`: send `setRotation` and `invertDisplay`.

## 2. Library only (no new commands)

| Function | Sent |
|---|---|
| `drawRotatedRect`, `fillRotatedRect` | 4 lines (56 bytes), 2 triangles (36 bytes): what Adafruit_GFX draws |
| `drawXBitmap` with background | the 1-bit bitmap command with background, bits reordered |
| `drawGrayscaleBitmap` with mask | the masked RGB565 command (2 bytes a pixel), or a new command (1 byte a pixel): decide |
| `drawChar` | cursor, colour, size, character, and the old settings back |
| `getTextBounds` for `String` and `F()`, `rotatePoint`, all getters | nothing |
| `setCursorX`, `setCursorY`, `setFont()` | the existing commands |
| `write...` functions, `startWrite`, `endWrite`, `display`, `clearDisplay` | as `draw...` / `fill...`, nothing, nothing, `flush`, `fillScreen(0)` |

## 3. New commands: library, iPhone app and web page

| Function | Now, as lines or pixels | As one command |
|---|---|---|
| `drawEllipse` 100x60 | 2400 bytes | about 14 |
| `fillEllipse` 100x60 | 744 bytes | about 14 |
| `fillQuarterCircle`, `drawCircleHelper`, `fillCircleHelper`, radius 40 | 480 to 580 bytes | 13 to 15 |
| `setTextSize(x, y)` | not possible | 6 |
| `utf8` | not possible | to be designed; capability bit 6 is reserved |

New capability bits say which displays have them. To decide: what a display without them gets (an older
app). Either the shape as lines, slow but visible, or nothing, with one warning on Serial.

## 4. Tests
- A host test that compares the class with the newest Adafruit_GFX header and fails when a public
  function is missing and not listed as unsupported. Adafruit_GFX still grows: ellipses, rotated
  rectangles, quarter circles and text getters all arrived since late 2025. Run it on GitHub for every
  pull request, and on a schedule to notice new Adafruit releases.
- `getTextBounds` against Adafruit_GFX with random text, fonts, sizes, wrap and rotations.
- The new shapes in `BLE_SelfTest`, in the web page's pixel comparison, and in the app.

## 5. Order
1. Library: sections 1, 2 and the coverage test.
2. Protocol for section 3, then the app and the web page, then the library functions that use it.
3. Board test with phone, browser and TFT; update the compatibility page; release the app first, then
   ESP32PhoneDisplay, then ESP32WebDisplay.

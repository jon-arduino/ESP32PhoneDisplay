# Adafruit_GFX compatibility

What a sketch written for Adafruit_GFX can expect from **ESP32PhoneDisplay 1.3**, on the iPhone and in
the browser ([ESP32WebDisplay](https://github.com/jon-arduino/ESP32WebDisplay)). Checked against
Adafruit GFX Library 2.0.1.

**In short:** the classic drawing set, text and custom fonts work. The newer shapes and some helper
functions are missing. Full compatibility is [planned for 1.4](plans/FullGfxPlan.md).

There are two display classes:

| | `ESP32PhoneDisplay` | `ESP32PhoneDisplay_Compat` |
|---|---|---|
| Is an `Adafruit_GFX` (can be passed as `Adafruit_GFX*` or `&`) | no | yes |
| Functions | the list below | all of Adafruit_GFX's, see [the exceptions](#esp32phonedisplay_compat) |
| Sent for a circle, a character, ... | one short command | many lines or pixels |

A call that `ESP32PhoneDisplay` does not have is a compile error ("has no member named ..."), so you
find out when you build.

## Supported by ESP32PhoneDisplay

| Area | Functions |
|---|---|
| Screen | `fillScreen`, `setRotation`, `invertDisplay`, `width`, `height` |
| Pixels and lines | `drawPixel`, `drawLine`, `drawFastHLine`, `drawFastVLine` |
| Shapes | `drawRect`, `fillRect`, `drawRoundRect`, `fillRoundRect`, `drawCircle`, `fillCircle`, `drawTriangle`, `fillTriangle` |
| Bitmaps | `drawBitmap` (with and without background colour), `drawXBitmap`, `drawRGBBitmap` (with and without mask), `drawGrayscaleBitmap` |
| Text | `print`, `println`, `printf`, `write`, `setCursor`, `setTextColor` (with and without background colour), `setTextSize(size)`, `setTextWrap`, `cp437`, `getTextBounds(const char *, ...)` |
| Fonts | `setFont` with any `GFXfont`, Adafruit's or your own |

## Not supported yet

| Area | Functions | Until 1.4, use |
|---|---|---|
| Ellipses | `drawEllipse`, `fillEllipse` | - |
| Rotated rectangles | `drawRotatedRect`, `fillRotatedRect`, `rotatePoint` | `drawLine`, or two `fillTriangle` |
| Part circles | `fillQuarterCircle`, `drawCircleHelper`, `fillCircleHelper` | `drawRoundRect`, `fillRoundRect` where they fit |
| Text | `setTextSize(x, y)` with different width and height | `setTextSize(size)` |
| | `drawChar` | `setCursor`, then `write` |
| | `getTextBounds` with a `String` or `F("...")` | `text.c_str()` for a `String` |
| | `utf8` (accented characters) | - |
| | `setFont()` with no argument | `setFont(nullptr)` |
| Bitmaps | `drawXBitmap` with a background colour | `fillRect`, then `drawXBitmap` |
| | `drawGrayscaleBitmap` with a mask | `drawRGBBitmap` with a mask |
| Reading settings back | `getRotation`, `getCursorX`, `getCursorY`, `getFont`, `getTextSizeX`, `getTextSizeY`, `getTextColor`, `getTextBgColor` | keep them in your sketch |
| Setting half a cursor | `setCursorX`, `setCursorY` | `setCursor(x, y)` |
| Driver functions | `startWrite`, `endWrite`, `writePixel`, `writeLine`, `writeFastHLine`, `writeFastVLine`, `writeFillRect` | the matching `draw...` or `fill...`; leave out `startWrite` and `endWrite` |
| OLED style | `display`, `clearDisplay` | `flush`, `fillScreen(0)` |

## Works differently

- `flush()` marks the end of a frame. Adafruit_GFX has no such call; call it after drawing.
- `drawGrayscaleBitmap` shows real gray. Adafruit_GFX uses the 8-bit gray value itself as the colour.

## Known problems in 1.3

- `getTextBounds` can be wrong for text that **wraps**: on a rotated screen (it uses the width of the
  screen before rotation), and with a custom font (it wraps at a slightly different place). With
  `setTextWrap(false)`, or text that fits on one line with some room to spare on an unrotated screen,
  it matches Adafruit_GFX. The text itself is always drawn correctly.
- `ESP32PhoneDisplay_Compat`: `setRotation` and `invertDisplay` do not reach the display. See below.
- In the browser, character 255 of the built-in font (without `cp437(true)`) draws a blank cell in the
  background colour; Adafruit_GFX 2.x draws nothing.

## ESP32PhoneDisplay_Compat

It is a real `Adafruit_GFX`, so everything your installed Adafruit GFX Library has compiles and draws,
ellipses and rotated rectangles included. But it sends only pixels, straight lines and filled
rectangles, so anything else becomes many commands: an ellipse outline 100 pixels wide is about 240.
Use it where code needs an `Adafruit_GFX`, and `ESP32PhoneDisplay` for the rest; see
[porting.md](porting.md) for using both in one sketch.

Do not use `setRotation` or `invertDisplay` on it in 1.3: the sketch's `width()` and `height()` change
but the display does not turn, so part of the drawing falls off the screen. For landscape, give the
constructor a landscape size instead, for example `ESP32PhoneDisplay_Compat tft(transport, 320, 240);`.

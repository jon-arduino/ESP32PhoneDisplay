# WiFi_DemoReel

Five demos in one sketch, shown on the iPhone over WiFi: Breakout, the classic
`graphicstest` pages, an analogue clock, meters and the Mandelbrot set.

1. Copy `secrets.h.example` to `secrets.h` and fill in your network. `secrets.h` is ignored by git.
2. Flash an ESP32 or ESP32-S3.
3. In the RemoteGFX app, open the WiFi list and pick `remotegfx-demo`.

**Next** changes demo. **Hold** freezes the picture, which is handy for screenshots.
Canvas: 320x600.

Sources: Breakout by Enrique Albertos (public domain); `graphicstest` after the Adafruit_GFX
example (BSD); clock and meters after Bodmer's TFT_eSPI examples. All are rewritten against
this library's API.

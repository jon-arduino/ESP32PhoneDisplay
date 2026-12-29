# WiFi_DemoReel

Classic sketches, ported from their sources, shown on the iPhone or iPad over WiFi.

| Demo | Source |
|---|---|
| Breakout | `examples/4_Showcase/Breakout2` (original game by Enrique Albertos, public domain) |
| Graphics Test | Adafruit_ILI9341 `graphicstest` (MIT) |
| Clock, Meters, Meter | TFT_eSPI `TFT_Clock`, `TFT_Meters`, `TFT_Meter_linear` (see `LICENSE-TFT_eSPI.txt`) |
| Mandelbrot | written for this example |

1. Copy `secrets.h.example` to `secrets.h` and fill in your network. `secrets.h` is ignored by git.
2. Flash an ESP32 or ESP32-S3.
3. In the RemoteGFX app, open the WiFi list and pick `remotegfx-demo`.

**Next** changes demo. **Hold** freezes the picture, which is handy for screenshots.
`Port_*.h` keeps each sketch's code; its first lines list what changed.
`PhoneTFT.h` supplies the display declaration and the TFT_eSPI text calls.

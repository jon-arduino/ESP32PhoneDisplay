# HighRes_Instruments

A dial, a sweeping chart and large readouts drawn at **1200 x 2400**, many times the size of the
usual TFT. The toolbar buttons **Low res** and **High res** switch between that and 240 x 480 with
the same layout code, so you can compare them.

## What it shows

- **Any size works** — the sketch picks the size in `begin()` and the app scales it to fit.
- **Lines need a width** — `thickLine()` draws two triangles; one pixel is hard to see.
- **Large text needs large fonts** — `Fonts.h` holds two, sent to the phone like any GFXfont.
- **Draw only what moves** — the needle, one slice of the chart and any number that changed.

## How to run

1. Flash an ESP32.
2. In the RemoteGFX app, connect over Bluetooth to **HighRes**. For WiFi, first put your network
   in `WIFI_SSID` / `WIFI_PASS`.
3. Press **Low res** and **High res** in the toolbar (or send `l` / `h` in the Serial Monitor).

Serial shows how long a full screen and each update take.

The sketch cannot ask the phone for its screen size. A screen with a different shape shows black
bars.

## Files

- `HighRes_Instruments.ino`: connection, buttons, timing
- `Panel.h`: the layout and drawing
- `SensorData.h`: made-up numbers; put your sensor reads here
- `Fonts.h`: digits and capitals made from DejaVu Sans Bold

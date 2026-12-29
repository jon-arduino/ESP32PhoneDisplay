// 4 Showcase  |  Transport: WiFi
// For: classic Adafruit_GFX and TFT_eSPI demos in one sketch.
//
// WiFi_DemoReel — classic demo sketches, ported from their sources, on an iPhone
// or iPad over WiFi.  Each Port_*.h is the original sketch with only what was
// needed to run it here; its first lines list the changes.
//
// Setup: copy secrets.h.example to secrets.h, fill in your network, flash, then
// pick "remotegfx-demo" in the RemoteGFX app's WiFi list.
//
// Toolbar buttons:  Next  — go to the next demo
//                   Hold  — freeze the picture (press again to carry on)
// The Serial monitor accepts the same as 'n' and 'h'.

#include <Arduino.h>
#include <ESP32PhoneDisplay.h>
#include <transport/WiFiTransport.h>
#include <touch/RemoteTouchScreen.h>
#include "PhoneTFT.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy secrets.h.example to secrets.h and fill in your WiFi network."
#endif

WiFiTransport     transport(WIFI_SSID, WIFI_PASSWORD, "remotegfx-demo");
PhoneTFT          display(transport);
RemoteTouchScreen ts(transport);

#include "Port_Breakout2.h"
#include "Port_graphicstest.h"
#include "Port_TFT_Clock.h"
#include "Port_TFT_Meters.h"
#include "Port_TFT_Meter_linear.h"
#include "DemoMandelbrot.h"

// w/h: the screen each sketch was written for (before its own setRotation()).
struct Demo { const char *title; uint16_t w, h; void (*start)(); void (*step)(); };

static const Demo DEMOS[] = {
    { "Breakout",      240, 320, breakout2::setup, breakout2::loop },
    { "Graphics Test", 240, 320, gfxtest::setup,   gfxtest::loop },
    { "Clock",         240, 320, [] { tft_clock::reset(); tft_clock::setup(); }, tft_clock::loop },
    { "Meters",        240, 320, [] { tft_meters::reset(); tft_meters::setup(); }, tft_meters::loop },
    { "Meter",         240, 320, [] { tft_meter_linear::reset(); tft_meter_linear::setup(); }, tft_meter_linear::loop },
    { "Mandelbrot",    mandelbrot::DISP_W, mandelbrot::DISP_H, mandelbrot::start, mandelbrot::step },
};
constexpr uint8_t DEMO_COUNT = sizeof(DEMOS) / sizeof(DEMOS[0]);

// Set in transport callbacks, read in loop().
static volatile bool online = false, redraw = false, next = false, holdToggle = false;
static uint8_t current = 0;
static bool    held = false;

static void startDemo()
{
    held = false;
    const Demo &d = DEMOS[current];
    display.begin(d.w, d.h);        // clears the title and buttons
    display.setRotation(0);
    display.setTextSize(1);
    display.setTextWrap(true);
    display.setTitle(d.title);
    display.setButton1("Next");
    display.setButton2("Hold");
    ts.begin(TOUCH_MODE_RESISTIVE, 30);   // sent last: "the display is current"
    DEMOS[current].start();
    display.flush();
}

void setup()
{
    Serial.begin(115200);
    transport.onDisplayAvailable([](bool available) {
        online = available;
        if (available) redraw = true;
    });
    transport.onRedrawRequest([]() { redraw = true; });
    transport.onDisconnected([]() { online = false; });
    transport.onKey([](uint8_t key) {
        if (key == '1') next = true;
        if (key == '2') holdToggle = true;
    });
    transport.begin();
    Serial.println("[Reel] waiting for the iPhone app");
}

void loop()
{
    while (Serial.available()) {
        const int c = Serial.read();
        if (c == 'n') next = true;
        if (c == 'h') holdToggle = true;
    }
    if (!online) { delay(50); return; }

    if (redraw) {
        redraw = false;
        startDemo();
    }
    if (next) {
        next = false;
        current = (current + 1) % DEMO_COUNT;
        startDemo();
    }
    if (holdToggle) {
        holdToggle = false;
        held = !held;
    }
    if (!held) {
        DEMOS[current].step();
        display.flush();
    }
    delay(2);
}

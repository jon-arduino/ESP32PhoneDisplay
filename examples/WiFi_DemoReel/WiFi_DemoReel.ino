// WiFi_DemoReel — Breakout and some classic Adafruit_GFX / TFT_eSPI demos on an
// iPhone over WiFi.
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

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy secrets.h.example to secrets.h and fill in your WiFi network."
#endif

WiFiTransport     transport(WIFI_SSID, WIFI_PASSWORD, "remotegfx-demo");
ESP32PhoneDisplay display(transport);
RemoteTouchScreen ts(transport);

#include "DemoBreakout.h"
#include "DemoGraphicsTest.h"
#include "DemoClock.h"
#include "DemoMeters.h"
#include "DemoMandelbrot.h"

struct Demo { const char *title; void (*start)(); void (*step)(); };

static const Demo DEMOS[] = {
    { "Breakout",      breakout::start,     breakout::step },
    { "Graphics Test", graphicstest::start, graphicstest::step },
    { "Clock",         clockdemo::start,    clockdemo::step },
    { "Meters",        meters::start,       meters::step },
    { "Mandelbrot",    mandelbrot::start,   mandelbrot::step },
};
constexpr uint8_t DEMO_COUNT = sizeof(DEMOS) / sizeof(DEMOS[0]);

// Set in transport callbacks, read in loop().
static volatile bool online = false, redraw = false, next = false, holdToggle = false;
static uint8_t current = 0;
static bool    held = false;

static void startDemo()
{
    held = false;
    display.setTitle(DEMOS[current].title);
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
        display.begin(DISP_W, DISP_H);
        display.setButton1("Next");
        display.setButton2("Hold");
        startDemo();
        ts.begin(TOUCH_MODE_RESISTIVE, 30);   // sent last: "the display is current"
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

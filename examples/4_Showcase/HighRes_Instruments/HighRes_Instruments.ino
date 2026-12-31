// 4 Showcase  |  Transport: BLE + WiFi
// For: seeing what a high-resolution screen looks like.
//
// HighRes_Instruments — a dial, a chart and large readouts at 1200 x 2400
//
// A physical TFT for an ESP32 is often 240 x 320.  The phone takes whatever size the sketch asks
// for in begin() and scales it to fit, so this one asks for 1200 x 2400.  The toolbar buttons
// "Low res" and "High res" switch between that and 240 x 480 with the same layout code, so the
// two can be compared.
//
// Shapes cost the same number of bytes at any size.  What makes high resolution look right is
// drawing lines with a real width (a single pixel is hard to see) and using large fonts instead
// of a scaled-up small one (see Fonts.h).
//
// Connect the RemoteGFX app over Bluetooth ("HighRes"), or over WiFi after putting your network
// in WIFI_SSID / WIFI_PASS.  Files: Panel.h draws, SensorData.h supplies the (made-up) numbers.
//
// Serial Monitor:  l = low res,  h = high res.  It prints how long drawing takes.

#include <ESP32PhoneDisplay.h>
#include <transport/BleTransport.h>
#include <transport/WiFiTransport.h>
#include <transport/MultiTransport.h>
#include "Panel.h"

const char *WIFI_SSID = "YOUR_SSID";
const char *WIFI_PASS = "YOUR_PASSWORD";

#define UPDATE_MS    100      // ten updates a second
#define LOW_SCALE      1      //  240 x  480
#define HIGH_SCALE     5      // 1200 x 2400

BleTransport      ble;
WiFiTransport     wifi(WIFI_SSID, WIFI_PASS);
MultiTransport    transport;
ESP32PhoneDisplay display(transport);
Panel             panel(display);

// Callbacks only set flags; all drawing is done in loop().
static volatile bool _repaint = false;
static volatile int  _scale   = HIGH_SCALE;

static void choose(int scale) { _scale = scale; _repaint = true; }

static void drawScreen()
{
    const uint32_t start = millis();
    panel.setScale(_scale);
    display.begin(panel.width(), panel.height());    // resets title and buttons
    display.setTitle("High Res");
    display.setButton1("Low res");
    display.setButton2("High res");
    panel.drawAll();
    display.flush();
    Serial.printf("[HighRes] %d x %d: full screen in %lu ms\n",
                  panel.width(), panel.height(), (unsigned long)(millis() - start));
}

void setup()
{
    Serial.begin(115200);

    ble.setDeviceName("HighRes");
    wifi.setDeviceName("HighRes");
    ble.setConnectionInterval(15, 30);
    transport.add(ble);
    transport.add(wifi);

    transport.onDisplayAvailable([](bool available) { if (available) _repaint = true; });
    transport.onRedrawRequest([]() { _repaint = true; });
    transport.onKey([](uint8_t key) {
        if (key == '1') choose(LOW_SCALE);
        if (key == '2') choose(HIGH_SCALE);
    });

    ble.begin();
    wifi.begin();
}

void loop()
{
    static uint32_t next = 0, report = 0, spent = 0, worst = 0, updates = 0;

    const int c = Serial.read();
    if (c == 'l') choose(LOW_SCALE);
    if (c == 'h') choose(HIGH_SCALE);

    if (_repaint) {
        _repaint = false;
        if (transport.canSend()) drawScreen();
        return;
    }

    if ((int32_t)(millis() - next) < 0) { delay(2); return; }
    next = millis() + UPDATE_MS;

    panel.add(readSensors());
    if (!transport.canSend()) return;                // nobody is looking

    const uint32_t start = micros();
    panel.update();
    display.flush();
    const uint32_t us = micros() - start;
    spent += us;
    updates++;
    if (us > worst) worst = us;

    if (millis() - report >= 5000) {
        report = millis();
        Serial.printf("[HighRes] %lu updates, average %lu ms, worst %lu ms\n", (unsigned long)updates,
                      (unsigned long)(spent / updates / 1000), (unsigned long)(worst / 1000));
        spent = worst = updates = 0;
    }
}

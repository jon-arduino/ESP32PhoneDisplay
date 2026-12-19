// TftBoard.h — the ESP32RemoteTFT hardware as a plain Adafruit_GFX display with a touch panel.
//
//   ESP32 DevKit V1 (WROOM-32) or ESP32-S3 (pins chosen by the board type) + 320x480 SPI ST7796S + FT6336U I2C capacitive touch.
//   Pins, driver set-up and touch calibration are the same as in the ESP32RemoteTFT project
//   (github.com/jon-arduino/ESP32RemoteTFT, include/BoardConfig.h).  Change them below if your
//   wiring differs.  Libraries: Adafruit GFX, Adafruit BusIO, "Adafruit ST7735 and ST7789 Library"
//   (it holds Adafruit_ST7796S).
//
//   tft          the display: pass it to MultiTransport::add(tft)
//   tftBegin()   call once in setup(), BEFORE adding it: initialises the display and touch, loads the
//                calibration (or asks for four taps on the crosshairs the first time)
//   tftTouch()   the touch reader for MultiTransport::setLocalTouch()
//
// The calibration is kept in NVS under the same name and layout as ESP32RemoteTFT ("remote-tft" /
// "cal"), so a board that was calibrated by that firmware needs no new calibration here, and the
// other way round.  Delete it by flashing ESP32RemoteTFT and choosing "Calibrate touch", or call
// tftForgetCalibration() once.
#pragma once

#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <Preferences.h>
#include <math.h>
#include <Adafruit_ST7796S.h>

namespace TftPins {
#if CONFIG_IDF_TARGET_ESP32S3
// ESP32-S3 (N16R8) wiring.  GPIO 35-37 (octal PSRAM) and 26-32 (flash) are not used.
constexpr int spiClock   = 18;    // SCK
constexpr int spiMosi    = 8;     // SDI
constexpr int spiMiso    = -1;    // SDO is not connected (SD card unused for now)
constexpr int tftCs      = 11;    // LCD_CS
constexpr int tftDc      = 9;     // LCD_RS
constexpr int tftReset   = 10;    // LCD_RST
constexpr int backlight  = 17;    // LED: driven high
constexpr int touchSda   = 6;     // CTP_SDA
constexpr int touchScl   = 15;    // CTP_SCL
constexpr int touchReset = 7;     // CTP_RST
constexpr int touchInt   = 5;     // CTP_INT (not used: the touch chip is polled)
#else
// ESP32 DevKit V1 (WROOM-32) wiring.
constexpr int spiClock   = 18;
constexpr int spiMosi    = 23;
constexpr int spiMiso    = 19;
constexpr int tftCs      = 27;
constexpr int tftDc      = 21;
constexpr int tftReset   = 22;    // -1 when tied to the ESP32 reset line
constexpr int backlight  = -1;    // -1 when the module wires it on
constexpr int touchSda   = 4;
constexpr int touchScl   = 17;
constexpr int touchReset = 16;    // -1 when wired without GPIO control
#endif
constexpr uint8_t touchAddress = 0x38;
constexpr bool bgr             = true;    // false if red and blue are swapped
constexpr bool inversion       = true;    // the panel needs inversion for normal colours
constexpr uint32_t spiHz       = 40000000;
constexpr int width  = 320;
constexpr int height = 480;
}

// The panel is permanently inverted at the hardware level, so a sketch's invertDisplay(i) is
// applied relative to that (same rule as ESP32RemoteTFT).
class TftPanel : public Adafruit_ST7796S {
public:
    using Adafruit_ST7796S::Adafruit_ST7796S;
    void invertDisplay(bool i) override { Adafruit_ST7796S::invertDisplay(i != TftPins::inversion); }
    void setupInversion()               { Adafruit_ST7796S::invertDisplay(TftPins::inversion); }
};

TftPanel tft(&SPI, TftPins::tftCs, TftPins::tftDc, TftPins::tftReset);

// ── Touch calibration (affine map from raw FT6336U coordinates to pixels) ─────
namespace TftCal {
struct Point { float x, y; };
struct Map {                       // same layout as ESP32RemoteTFT's Calibration
    float ax, bx, cx, ay, by, cy;
    Point apply(Point p) const { return { ax * p.x + bx * p.y + cx, ay * p.x + by * p.y + cy }; }
    bool valid() const {
        return isfinite(ax) && isfinite(bx) && isfinite(cx) && isfinite(ay) && isfinite(by) && isfinite(cy) &&
               fabsf(ax * by - bx * ay) > 0.000001f;
    }
};
struct Stored { uint32_t version; Map value; };
constexpr uint32_t kVersion = 1;
inline bool solve(const Point raw[3], const Point target[3], Map &out) {
    const float d = raw[0].x * (raw[1].y - raw[2].y) + raw[1].x * (raw[2].y - raw[0].y) + raw[2].x * (raw[0].y - raw[1].y);
    if (fabsf(d) < 100.0f) return false;
    auto co = [&](float p0, float p1, float p2, float &a, float &b, float &c) {
        a = (p0 * (raw[1].y - raw[2].y) + p1 * (raw[2].y - raw[0].y) + p2 * (raw[0].y - raw[1].y)) / d;
        b = (p0 * (raw[2].x - raw[1].x) + p1 * (raw[0].x - raw[2].x) + p2 * (raw[1].x - raw[0].x)) / d;
        c = (p0 * (raw[1].x * raw[2].y - raw[2].x * raw[1].y) + p1 * (raw[2].x * raw[0].y - raw[0].x * raw[2].y) +
             p2 * (raw[0].x * raw[1].y - raw[1].x * raw[0].y)) / d;
    };
    co(target[0].x, target[1].x, target[2].x, out.ax, out.bx, out.cx);
    co(target[0].y, target[1].y, target[2].y, out.ay, out.by, out.cy);
    return out.valid();
}
}

static TftCal::Map  _tftMap{};
static Preferences  _tftPrefs;

// One raw FT6336U reading.  Returns false when the finger is up (or the chip does not answer).
static bool _tftReadRaw(float &rx, float &ry)
{
    Wire.beginTransmission(TftPins::touchAddress);
    Wire.write(0x02);                                   // touch count, then the first point
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(TftPins::touchAddress, (uint8_t)5) != 5) return false;
    const uint8_t count = Wire.read() & 0x0F;
    const uint8_t xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
    if (count == 0 || count > 2) return false;
    rx = (float)(((xh & 0x0F) << 8) | xl);
    ry = (float)(((yh & 0x0F) << 8) | yl);
    return true;
}

// The touch reader for MultiTransport::setLocalTouch(): true while touched, x/y in TFT pixels.
// Reads the chip at most every 10 ms; in between it repeats the last answer.
static bool tftTouch(int16_t &x, int16_t &y)
{
    static uint32_t last = 0; static bool down = false; static int16_t lx = 0, ly = 0;
    uint32_t now = millis();
    if (now - last >= 10) {
        last = now;
        float rx, ry;
        down = _tftReadRaw(rx, ry);
        if (down) {
            TftCal::Point p = _tftMap.apply({ rx, ry });
            if (p.x < 0) p.x = 0;
            if (p.y < 0) p.y = 0;
            if (p.x > TftPins::width - 1)  p.x = TftPins::width - 1;
            if (p.y > TftPins::height - 1) p.y = TftPins::height - 1;
            lx = (int16_t)p.x; ly = (int16_t)p.y;
        }
    }
    x = lx; y = ly;
    return down;
}

static void tftForgetCalibration() { _tftPrefs.remove("cal"); }

static bool _tftLoadCalibration()
{
    TftCal::Stored s{};
    if (_tftPrefs.getBytesLength("cal") != sizeof(s) || _tftPrefs.getBytes("cal", &s, sizeof(s)) != sizeof(s) ||
        s.version != TftCal::kVersion || !s.value.valid()) return false;
    _tftMap = s.value;
    return true;
}

// Wait for one tap (finger down, then up) and return the raw position of the touch.
static void _tftWaitTap(float &rx, float &ry)
{
    float x, y;
    while (_tftReadRaw(x, y)) delay(10);                // finger still down from before
    for (;;) { if (_tftReadRaw(x, y)) break; delay(10); }
    rx = x; ry = y;
    float a, b;
    while (_tftReadRaw(a, b)) { rx = a; ry = b; delay(10); }   // keep the last position before release
}

static void _tftCalibrate()
{
    static const TftCal::Point targets[4] = { {35, 120}, {284, 120}, {35, 430}, {284, 430} };
    for (;;) {
        TftCal::Point raw[3];
        TftCal::Map m{};
        for (int i = 0; i < 4; i++) {
            tft.fillScreen(0x0841);
            tft.setTextColor(0xFFFF); tft.setTextSize(2);
            tft.setCursor(20, 20); tft.print("Touch calibration");
            tft.setTextSize(1); tft.setCursor(20, 50); tft.print("Tap the crosshair, then release.");
            tft.setCursor(20, 65); tft.print("Point "); tft.print(i + 1); tft.print(" of 4");
            tft.drawCircle((int16_t)targets[i].x, (int16_t)targets[i].y, 13, 0xFFFF);
            tft.drawFastHLine((int16_t)targets[i].x - 20, (int16_t)targets[i].y, 41, 0x05BF);
            tft.drawFastVLine((int16_t)targets[i].x, (int16_t)targets[i].y - 20, 41, 0x05BF);
            float rx, ry; _tftWaitTap(rx, ry);
            if (i < 3) {
                raw[i] = { rx, ry };
                if (i == 2 && !TftCal::solve(raw, targets, m)) { i = -1; continue; }   // bad points: start over
            } else {
                TftCal::Point r = m.apply({ rx, ry });
                float dx = r.x - targets[3].x, dy = r.y - targets[3].y;
                if (dx * dx + dy * dy > 30 * 30) { Serial.println("[TFT] calibration check failed, again"); goto again; }
                TftCal::Stored s{ TftCal::kVersion, m };
                if (_tftPrefs.putBytes("cal", &s, sizeof(s)) != sizeof(s)) Serial.println("[TFT] could not save the calibration");
                _tftMap = m;
                Serial.println("[TFT] touch calibration saved");
                return;
            }
        }
    again:;
    }
}

// Initialise the display and the touch panel.  Blocks for the calibration the first time.
static bool tftBegin()
{
    SPI.begin(TftPins::spiClock, TftPins::spiMiso, TftPins::spiMosi, TftPins::tftCs);
    if (TftPins::backlight >= 0) { pinMode(TftPins::backlight, OUTPUT); digitalWrite(TftPins::backlight, HIGH); }
    tft.init(TftPins::width, TftPins::height, 0, 0, TftPins::bgr ? ST7796S_BGR : ST7796S_RGB);
    tft.setupInversion();
    tft.setSPISpeed(TftPins::spiHz);
    tft.setRotation(0);                                  // portrait 320 x 480, as the touch map expects
    tft.fillScreen(0x0000);

    if (!Wire.begin(TftPins::touchSda, TftPins::touchScl)) { Serial.println("[TFT] I2C init failed"); return false; }
    if (TftPins::touchReset >= 0) {
        pinMode(TftPins::touchReset, OUTPUT);
        digitalWrite(TftPins::touchReset, LOW);  delay(10);
        digitalWrite(TftPins::touchReset, HIGH); delay(200);
    }
    Wire.beginTransmission(TftPins::touchAddress);
    if (Wire.endTransmission() != 0) { Serial.println("[TFT] FT6336U does not answer: check the I2C wiring"); return false; }
    if (!_tftPrefs.begin("remote-tft", false)) { Serial.println("[TFT] cannot open NVS"); return false; }
    if (!_tftLoadCalibration()) _tftCalibrate();
    return true;
}

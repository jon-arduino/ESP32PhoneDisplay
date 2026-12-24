// Analogue meter and bar gauges, after the TFT_eSPI examples "TFT_Meter_linear"
// and "TFT_Meters" (Bodmer), redrawn with Adafruit_GFX calls.
#pragma once
#include "DemoCommon.h"

namespace meters {

constexpr int16_t PX = DISP_W / 2, PY = 240, R = 168;   // needle pivot, scale radius
static float    phase = 0;
static int16_t  lastValue = -1;
static int16_t  lastLevel[6];
static uint32_t nextFrame = 0;

static void polar(float value, int16_t radius, int16_t &x, int16_t &y)
{
    const float a = (-140.0f + value) * DEG_TO_RAD;       // 0..100 -> -140..-40 degrees
    x = PX + lroundf(cosf(a) * radius);
    y = PY + lroundf(sinf(a) * radius);
}

static void band(float from, float to, uint16_t colour)
{
    for (float v = from; v < to; v += 2) {
        int16_t ax, ay, bx, by, cx, cy, dx, dy;
        polar(v, R - 18, ax, ay);  polar(v, R, bx, by);
        polar(v + 2, R - 18, cx, cy);  polar(v + 2, R, dx, dy);
        display.fillTriangle(ax, ay, bx, by, cx, cy, colour);
        display.fillTriangle(bx, by, dx, dy, cx, cy, colour);
    }
}

static void needle(int16_t value, uint16_t colour)
{
    int16_t tx, ty;
    polar(value, R - 26, tx, ty);
    for (int8_t o = -2; o <= 2; o++) display.drawLine(PX + o, PY - 30, tx, ty, colour);
}

static void dialText()
{
    display.setTextSize(3);
    display.setTextColor(BLACK);
    printCentred("%RH", PX, PY - 75);
}

static void start()
{
    display.fillScreen(BLACK);
    display.fillRoundRect(4, 4, DISP_W - 8, 270, 10, WHITE);
    band(50, 75, GREEN);
    band(75, 90, ORANGE);
    band(90, 100, RED);
    display.setTextSize(2);
    display.setTextColor(BLACK);
    for (int v = 0; v <= 100; v += 5) {
        int16_t ax, ay, bx, by;
        polar(v, R, ax, ay);
        polar(v, v % 25 == 0 ? R - 24 : R - 12, bx, by);
        display.drawLine(ax, ay, bx, by, BLACK);
        if (v % 25 == 0) {
            int16_t tx, ty;
            char buf[4];
            snprintf(buf, sizeof(buf), "%d", v);
            polar(v, R + 16, tx, ty);
            printCentred(buf, tx, ty - 8);
        }
    }
    dialText();
    display.fillCircle(PX, PY - 4, 14, DARKGREY);

    const char *names[6] = { "A0", "A1", "A2", "A3", "A4", "A5" };
    display.setTextSize(2);
    display.setTextColor(WHITE);
    for (int i = 0; i < 6; i++) {
        const int16_t x = 8 + i * 52;
        display.drawRoundRect(x, 292, 44, 300, 6, GREY);
        printCentred(names[i], x + 22, 566);
        lastLevel[i] = 0;
    }
    lastValue = -1;
    phase = 0.6f;
}

static void bar(int i, int16_t level)          // level 0..50, one block per step
{
    const int16_t x = 8 + i * 52 + 7;
    for (int16_t n = min(level, lastLevel[i]); n < max(level, lastLevel[i]); n++) {
        uint16_t c = n < 28 ? GREEN : n < 39 ? YELLOW : n < 45 ? ORANGE : RED;
        display.fillRect(x, 550 - n * 5, 30, 4, n < level ? c : BLACK);
    }
    lastLevel[i] = level;
}

static void step()
{
    if ((int32_t)(millis() - nextFrame) < 0) return;
    nextFrame = millis() + 50;
    phase += 0.06f;
    const int16_t value = 55 + lroundf(35 * sinf(phase * 0.7f));
    if (value != lastValue) {
        if (lastValue >= 0) needle(lastValue, WHITE);
        dialText();
        needle(value, MAGENTA);
        display.fillCircle(PX, PY - 4, 14, DARKGREY);
        lastValue = value;
    }
    for (int i = 0; i < 6; i++) bar(i, 27 + lroundf(21 * sinf(phase + i * 0.9f)));
}

} // namespace meters

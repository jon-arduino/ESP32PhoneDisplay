// Analogue clock, after the TFT_eSPI example "TFT_Clock" (Bodmer, based on a
// sketch by Gilchrist), redrawn with Adafruit_GFX calls.
#pragma once
#include "DemoCommon.h"
#include <Fonts/FreeSansBold18pt7b.h>

namespace clockdemo {

constexpr int16_t CX = DISP_W / 2, CY = 230, R = 150;
static uint32_t seconds = 0, nextTick = 0;

struct Hand { float deg; int16_t len, half; uint16_t colour; };

static void hand(const Hand &h, uint16_t colour)
{
    const float a = (h.deg - 90) * DEG_TO_RAD, c = cosf(a), s = sinf(a);
    const int16_t tx = CX + lroundf(c * h.len), ty = CY + lroundf(s * h.len);
    const int16_t dx = lroundf(-s * h.half), dy = lroundf(c * h.half);
    display.fillTriangle(CX + dx, CY + dy, CX - dx, CY - dy, tx, ty, colour);
}

static void hands(uint32_t t, bool erase)
{
    const Hand hr  { (t % 43200) / 120.0f, 75, 7, WHITE };
    const Hand min { (t % 3600) / 10.0f,  108, 5, WHITE };
    const Hand sec { (t % 60) * 6.0f,     112, 2, RED };
    hand(hr,  erase ? BLACK : hr.colour);
    hand(min, erase ? BLACK : min.colour);
    hand(sec, erase ? BLACK : sec.colour);
}

static void digital()
{
    char buf[9];
    snprintf(buf, sizeof(buf), "%02u:%02u:%02u", (unsigned)((seconds / 3600) % 24),
             (unsigned)((seconds / 60) % 60), (unsigned)(seconds % 60));
    display.fillRect(40, 440, DISP_W - 80, 44, BLACK);
    display.setFont(&FreeSansBold18pt7b);
    display.setTextSize(1);
    display.setTextColor(CYAN);
    printCentred(buf, CX, 474);
    display.setFont(nullptr);
}

static void start()
{
    seconds = 10 * 3600 + 9 * 60 + 30;
    display.fillScreen(BLACK);
    display.fillCircle(CX, CY, R, GREEN);
    display.fillCircle(CX, CY, R - 8, BLACK);
    for (int d = 0; d < 360; d += 6) {
        const float a = d * DEG_TO_RAD, c = cosf(a), s = sinf(a);
        if (d % 30 == 0)
            display.drawLine(CX + c * (R - 12), CY + s * (R - 12), CX + c * (R - 28), CY + s * (R - 28), GREEN);
        else
            display.fillCircle(CX + c * (R - 16), CY + s * (R - 16), 1, WHITE);
    }
    display.setTextSize(3);
    display.setTextColor(WHITE);
    printCentred("12", CX, CY - R + 34);
    printCentred("6",  CX, CY + R - 54);
    printCentred("3",  CX + R - 44, CY - 11);
    printCentred("9",  CX - R + 44, CY - 11);
    display.setTextSize(2);
    display.setTextColor(GREY);
    printCentred("Time flies", CX, 540);
    hands(seconds, false);
    display.fillCircle(CX, CY, 6, RED);
    digital();
    nextTick = millis() + 1000;
}

static void step()
{
    if ((int32_t)(millis() - nextTick) < 0) return;
    nextTick += 1000;
    hands(seconds, true);
    seconds++;
    hands(seconds, false);
    display.fillCircle(CX, CY, 6, RED);
    digital();
}

} // namespace clockdemo

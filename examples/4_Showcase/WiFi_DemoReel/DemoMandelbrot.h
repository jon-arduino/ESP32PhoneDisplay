// The Mandelbrot set, drawn line by line with drawFastHLine(). The real axis
// runs down the screen so that the whole set suits a portrait display.
#pragma once
#include "PhoneTFT.h"
#include <math.h>

namespace mandelbrot {

constexpr int16_t  DISP_W = 960, DISP_H = 1800;   // any size works; the app scales it

constexpr int MAX_ITER = 64;
static int16_t row = 0;

static uint16_t colour(int n)
{
    if (n >= MAX_ITER) return TFT_BLACK;
    const float t = sqrtf((float)n / MAX_ITER);
    return PhoneTFT::color565(9 * (1 - t) * t * t * t * 255,
               15 * (1 - t) * (1 - t) * t * t * 255,
               min(255.0f, 40 + 8.5f * (1 - t) * (1 - t) * (1 - t) * t * 255));
}

static int iterations(float cr, float ci)
{
    float zr = 0, zi = 0;
    int n = 0;
    while (n < MAX_ITER && zr * zr + zi * zi < 4.0f) {
        const float t = zr * zr - zi * zi + cr;
        zi = 2 * zr * zi + ci;
        zr = t;
        n++;
    }
    return n;
}

static void start() { row = 0; display.fillScreen(TFT_BLACK); }

static void step()
{
    for (int k = 0; k < 8 && row < DISP_H; k++, row++) {
        const float scale = 2.7f / DISP_H;                 // same scale on both axes
        const float cr = -2.05f + row * scale;
        int16_t runStart = 0;
        uint16_t runColour = colour(iterations(cr, -(DISP_W / 2) * scale));
        for (int16_t x = 1; x <= DISP_W; x++) {
            const uint16_t c = x < DISP_W ? colour(iterations(cr, (x - DISP_W / 2) * scale)) : (uint16_t)~runColour;
            if (c != runColour) {
                display.drawFastHLine(runStart, row, x - runStart, runColour);
                runStart = x;
                runColour = c;
            }
        }
    }
}

} // namespace mandelbrot

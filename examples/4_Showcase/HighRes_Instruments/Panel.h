// The instrument panel: a dial with a needle, a sweeping chart and two large readouts.
//
// The layout is written in units of a 240 x 480 screen and multiplied by the scale, so the same
// code draws at 240 x 480 (scale 1, built-in font) and at 1200 x 2400 (scale 5, smooth fonts).
// drawAll() draws everything from what the panel remembers; update() draws only what changed.
#pragma once
#include <ESP32PhoneDisplay.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "Fonts.h"
#include "SensorData.h"

class Panel {
public:
    static constexpr int BASE_W = 240, BASE_H = 480;

    explicit Panel(ESP32PhoneDisplay &display) : d(display) {}

    void setScale(int scale) { s = scale; }
    int  width()  const { return BASE_W * s; }
    int  height() const { return BASE_H * s; }

    // Keep a new reading.  Call it whether or not anything is drawn.
    void add(const Reading &r)
    {
        now = r;
        head = (head + 1) % SAMPLES;
        history[head] = (uint8_t)constrain(r.load, 0.0f, 100.0f);
    }

    void drawAll()
    {
        d.fillScreen(BG);
        text(120, 14, "INSTRUMENTS", WHITE, false);

        drawDial();
        drawNeedle(angleFor(now.rpm), RED);
        drawHub();
        shownAngle = angleFor(now.rpm);
        text(DIAL_X, 214, "RPM X100", GREY, false);

        text(CHART_X + 24, CHART_Y - 9, "LOAD %", GREY, false);
        drawGrid(CHART_X, CHART_W);
        for (int i = 1; i < SAMPLES; i++)
            if (!inGap(i)) drawSegment(i);

        text(62, 392, "TEMP C", GREY, false);
        text(178, 392, "HUMID %", GREY, false);

        char size[24];
        snprintf(size, sizeof(size), "%d X %d", width(), height());
        text(120, 468, size, YELLOW, false);

        shownRpm[0] = shownTemp[0] = shownHum[0] = '\0';
        drawValues();
    }

    void update()
    {
        const float a = angleFor(now.rpm);
        if (fabsf(a - shownAngle) > 0.004f) {
            drawNeedle(shownAngle, BG);
            drawNeedle(a, RED);
            drawHub();
            shownAngle = a;
        }
        sweepChart();
        drawValues();
    }

private:
    static constexpr uint16_t BG = 0x0000, WHITE = 0xFFFF, RED = 0xF800, GREEN = 0x07E0,
                              YELLOW = 0xFFE0, GREY = 0x9CD3, GRID = 0x2945, CYAN = 0x07FF;
    static constexpr int DIAL_X = 120, DIAL_Y = 130;
    static constexpr int CHART_X = 8, CHART_Y = 252, CHART_W = 224, CHART_H = 116;
    static constexpr int STEP = 2;                          // chart units per sample
    static constexpr int GAP  = 4;                          // samples left empty ahead of the pen
    static constexpr int SAMPLES = CHART_W / STEP + 1;

    ESP32PhoneDisplay &d;
    int      s = 5;
    Reading  now = {0, 0, 0, 0};
    uint8_t  history[SAMPLES] = {0};
    int      head = 0;
    float    shownAngle = 0;
    char     shownRpm[8] = "", shownTemp[8] = "", shownHum[8] = "";

    int px(float units) const { return (int)lroundf(units * s); }

    // Centred on (x, y).  big: the large readout digits.
    void text(float x, float y, const char *str, uint16_t colour, bool big)
    {
        d.setTextColor(colour);
        d.setTextWrap(false);
        if (s == 1) {
            d.setFont(nullptr);
            d.setTextSize(big ? 3 : 1);
        } else {
            d.setFont(big ? &bigDigits : &labelFont);
            d.setTextSize(1);
        }
        int16_t bx, by;
        uint16_t bw, bh;
        d.getTextBounds(str, 0, 0, &bx, &by, &bw, &bh);
        d.setCursor(px(x) - bw / 2 - bx, px(y) - bh / 2 - by);
        d.print(str);
    }

    // A line with a width given in layout units.  One pixel would be hard to see at high res.
    void thickLine(float x0, float y0, float x1, float y1, float w, uint16_t colour)
    {
        const float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
        if (s == 1 && w <= 1.5f) { d.drawLine(px(x0), px(y0), px(x1), px(y1), colour); return; }
        if (len <= 0) return;
        const float ox = -dy / len * w / 2, oy = dx / len * w / 2;
        d.fillTriangle(px(x0 + ox), px(y0 + oy), px(x0 - ox), px(y0 - oy), px(x1 + ox), px(y1 + oy), colour);
        d.fillTriangle(px(x1 + ox), px(y1 + oy), px(x0 - ox), px(y0 - oy), px(x1 - ox), px(y1 - oy), colour);
    }

    // 0..100 sweeps 270 degrees, clockwise from the lower left.
    static float angleFor(float v) { return (135 + 270 * constrain(v, 0.0f, 100.0f) / 100) * (float)M_PI / 180; }
    static float atX(float r, float a) { return DIAL_X + r * cosf(a); }
    static float atY(float r, float a) { return DIAL_Y + r * sinf(a); }

    void drawDial()
    {
        for (int i = 0; i < 90; i++) {                      // the rim, in short straight pieces
            const float a = angleFor(i * 100.0f / 90), b = angleFor((i + 1) * 100.0f / 90);
            thickLine(atX(96, a), atY(96, a), atX(96, b), atY(96, b), 2.5f, i >= 72 ? RED : WHITE);
        }
        for (int v = 0; v <= 100; v += 2) {                 // ticks
            const bool major = v % 20 == 0, mid = v % 10 == 0;
            const float a = angleFor(v), inner = major ? 80 : mid ? 85 : 89;
            thickLine(atX(inner, a), atY(inner, a), atX(94, a), atY(94, a), major ? 2.0f : 0.8f, WHITE);
        }
        for (int v = 0; v <= 100; v += 20) {
            char n[5];
            snprintf(n, sizeof(n), "%d", v);
            const float a = angleFor(v);
            text(atX(70, a), atY(70, a), n, WHITE, false);
        }
    }

    // Stops short of the dial's numbers, so erasing it damages nothing.
    void drawNeedle(float a, uint16_t colour)
    {
        const float ox = -sinf(a) * 3.5f, oy = cosf(a) * 3.5f;
        d.fillTriangle(px(DIAL_X + ox), px(DIAL_Y + oy), px(DIAL_X - ox), px(DIAL_Y - oy),
                       px(atX(59, a)), px(atY(59, a)), colour);
    }

    void drawHub()
    {
        d.fillCircle(px(DIAL_X), px(DIAL_Y), px(8), GREY);
        d.fillCircle(px(DIAL_X), px(DIAL_Y), px(3), BG);
    }

    void readout(float x, float y, float w, const char *str, char *shown, uint16_t colour)
    {
        if (strcmp(str, shown) == 0) return;
        strcpy(shown, str);
        d.fillRect(px(x - w / 2), px(y - 15), px(w), px(30), BG);
        text(x, y, str, colour, true);
    }

    void drawValues()
    {
        char v[8];
        snprintf(v, sizeof(v), "%d", (int)lroundf(now.rpm));
        readout(DIAL_X, 189, 66, v, shownRpm, WHITE);
        snprintf(v, sizeof(v), "%.1f", now.tempC);
        readout(62, 424, 112, v, shownTemp, GREEN);
        snprintf(v, sizeof(v), "%d", (int)lroundf(now.humidity));
        readout(178, 424, 112, v, shownHum, CYAN);
    }

    // Grid lines inside the columns [x, x + w].
    void drawGrid(float x, float w)
    {
        const int top = px(CHART_Y), h = px(CHART_H);
        for (int i = 0; i <= 4; i++)
            d.fillRect(px(x), top + h * i / 4, px(x + w) - px(x), s > 1 ? 2 : 1, GRID);
    }

    float sampleY(int i) const { return CHART_Y + CHART_H - 1 - history[i] * (CHART_H - 2) / 100.0f; }

    // The newest sample sits at column `head`; GAP columns ahead of it are left empty.
    bool inGap(int i) const { return i > head && i <= head + GAP; }

    void drawSegment(int i)
    {
        thickLine(CHART_X + (i - 1) * STEP, sampleY(i - 1), CHART_X + i * STEP, sampleY(i), 1.6f, GREEN);
    }

    // Clears the whole gap ahead of the pen on every update, not just the newest slice, so
    // anything a full redraw (or a lost command) left there goes away at once.
    void sweepChart()
    {
        const int left  = head == 0 ? CHART_X - 1 : CHART_X + head * STEP + 1;
        // The line's last point reaches one column past the chart, so the gap does too at that end.
        const int right = head + GAP >= SAMPLES - 1 ? CHART_X + CHART_W + 2 : CHART_X + (head + GAP) * STEP + 1;
        if (right > left) {
            d.fillRect(px(left), px(CHART_Y - 1), px(right - left), px(CHART_H + 2), BG);
            const int from = max(left, (int)CHART_X), to = min(right, CHART_X + CHART_W);
            if (to > from) drawGrid(from, to - from);
        }
        if (head > 0) drawSegment(head);
    }
};

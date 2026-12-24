// Classic "graphicstest" pages, after the Adafruit_GFX example of that name
// (written by Limor Fried / Adafruit Industries, BSD licence).
// One page at a time, so each can be looked at (or captured).
#pragma once
#include "DemoCommon.h"

namespace graphicstest {

constexpr uint8_t PAGES = 5;
constexpr uint32_t PAGE_MS = 4000;
static uint8_t  page = 0;
static uint32_t shownAt = 0;

static void lines()
{
    for (int16_t x = 0; x < DISP_W; x += 10) display.drawLine(0, 0, x, DISP_H - 1, CYAN);
    for (int16_t y = 0; y < DISP_H; y += 12) display.drawLine(0, 0, DISP_W - 1, y, CYAN);
    for (int16_t x = 0; x < DISP_W; x += 10) display.drawLine(DISP_W - 1, DISP_H - 1, x, 0, MAGENTA);
    for (int16_t y = 0; y < DISP_H; y += 12) display.drawLine(DISP_W - 1, DISP_H - 1, 0, y, MAGENTA);
}

static void rects()
{
    const int16_t cx = DISP_W / 2, cy = DISP_H / 2;
    for (int16_t i = DISP_W - 4, n = 0; i > 8; i -= 18, n++) {
        const int16_t h = i * (DISP_H - 8) / DISP_W;
        display.fillRect(cx - i / 2, cy - h / 2, i, h, rgb(255, 40 + n * 12, 0));
        display.drawRect(cx - i / 2, cy - h / 2, i, h, WHITE);
    }
}

static void circles()
{
    const int16_t r = 32;
    for (int16_t y = 40, row = 0; y < DISP_H; y += 2 * r, row++)
        for (int16_t x = r, col = 0; x < DISP_W; x += 2 * r, col++) {
            display.fillCircle(x, y, r - 3, rgb(40 + col * 50, 60 + row * 20, 255 - row * 22));
            display.drawCircle(x, y, r, WHITE);
        }
}

static void triangles()
{
    const int16_t cx = DISP_W / 2, cy = DISP_H / 2;
    for (int16_t i = DISP_W / 2, n = 0; i > 10; i -= 10, n++)
        display.fillTriangle(cx, cy - i * 17 / 10, cx - i, cy + i * 17 / 10, cx + i, cy + i * 17 / 10,
                             (n & 1) ? rgb(0, 40 + n * 13, 80) : rgb(0, 120 + n * 9, 255 - n * 8));
}

static void text()
{
    display.setCursor(10, 40);
    display.setTextColor(WHITE);  display.setTextSize(2); display.println("Hello World!");
    display.setCursor(10, 80);
    display.setTextColor(YELLOW); display.setTextSize(4); display.println("1234.56");
    display.setCursor(10, 130);
    display.setTextColor(RED);    display.setTextSize(5); display.println("DEADBEEF");
    display.setCursor(10, 200);
    display.setTextColor(GREEN);  display.setTextSize(7); display.println("ESP32");
    display.setTextSize(3);
    display.setCursor(10, 280);   display.println("draws it,");
    display.setCursor(10, 310);   display.println("iPhone shows it.");
    display.setTextColor(CYAN);   display.setTextSize(2);
    for (int i = 0; i < 8; i++) {
        display.setCursor(10, 370 + i * 24);
        display.print("fillRect("); display.print(i * 16); display.print(", "); display.print(i * 24);
        display.print(");");
    }
}

static void show()
{
    display.fillScreen(BLACK);
    switch (page) {
        case 0: text();      break;
        case 1: lines();     break;
        case 2: rects();     break;
        case 3: circles();   break;
        default: triangles(); break;
    }
    shownAt = millis();
}

static void start() { page = 0; show(); }

static void step()
{
    if (millis() - shownAt < PAGE_MS) return;
    page = (page + 1) % PAGES;
    show();
}

} // namespace graphicstest

// Shared by the demos: the display objects, canvas size and a few helpers.
#pragma once

#include <Arduino.h>
#include <math.h>
#include <ESP32PhoneDisplay.h>
#include <touch/RemoteTouchScreen.h>

extern ESP32PhoneDisplay display;
extern RemoteTouchScreen ts;

// A tall canvas, so that the picture fills most of a large iPhone screen.
constexpr int16_t DISP_W = 320;
constexpr int16_t DISP_H = 600;

constexpr uint16_t BLACK = 0x0000, WHITE = 0xFFFF, RED = 0xF800, GREEN = 0x07E0,
                   BLUE = 0x001F, CYAN = 0x07FF, MAGENTA = 0xF81F, YELLOW = 0xFFE0,
                   ORANGE = 0xFD20, GREY = 0x8410, DARKGREY = 0x4208, NAVY = 0x000F;

inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

// Print text centred on cx with the cursor at y (top of text for the built-in
// font, baseline for a GFXfont).
inline void printCentred(const char *s, int16_t cx, int16_t y)
{
    int16_t x1, y1; uint16_t w, h;
    display.getTextBounds(s, 0, y, &x1, &y1, &w, &h);
    display.setCursor(cx - (int16_t)(w / 2) - x1, y);
    display.print(s);
}

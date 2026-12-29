// The display declaration that the ported sketches use: ESP32PhoneDisplay plus
// the few TFT_eSPI calls they need.  Text in fonts 2 and 4 is drawn with
// TFT_eSPI's own glyphs (Font16, Font32rle) as 1-bit bitmaps.
#pragma once

#include <Arduino.h>
#include <ESP32PhoneDisplay.h>
#include <touch/RemoteTouchScreen.h>
#include <pgmspace.h>
#include "Font16.h"
#include "Font32rle.h"

#define TFT_BLACK     0x0000
#define TFT_WHITE     0xFFFF
#define TFT_RED       0xF800
#define TFT_GREEN     0x07E0
#define TFT_BLUE      0x001F
#define TFT_CYAN      0x07FF
#define TFT_MAGENTA   0xF81F
#define TFT_YELLOW    0xFFE0
#define TFT_ORANGE    0xFDA0

#define ILI9341_BLACK   0x0000
#define ILI9341_WHITE   0xFFFF
#define ILI9341_RED     0xF800
#define ILI9341_GREEN   0x07E0
#define ILI9341_BLUE    0x001F
#define ILI9341_CYAN    0x07FF
#define ILI9341_MAGENTA 0xF81F
#define ILI9341_YELLOW  0xFFE0

class PhoneTFT : public ESP32PhoneDisplay
{
public:
    explicit PhoneTFT(GraphicsTransport &t) : ESP32PhoneDisplay(t) {}

    void init() {}      // the reel calls begin(w, h)

    static uint16_t color565(uint8_t r, uint8_t g, uint8_t b)
    {
        return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    }

    // As in TFT_eSPI, one colour means a transparent background.
    void setTextColor(uint16_t c)              { _fg = _bg = c;          ESP32PhoneDisplay::setTextColor(c); }
    void setTextColor(uint16_t fg, uint16_t bg){ _fg = fg; _bg = bg;     ESP32PhoneDisplay::setTextColor(fg, bg); }

    void drawString(const char *s, int32_t x, int32_t y, uint8_t font)
    {
        for (; *s; s++) x += glyph((uint8_t)*s, x, y, font);
    }
    void drawCentreString(const char *s, int32_t x, int32_t y, uint8_t font)
    {
        drawString(s, x - textWidth(s, font) / 2, y, font);
    }
    void drawRightString(const char *s, int32_t x, int32_t y, uint8_t font)
    {
        drawString(s, x - textWidth(s, font), y, font);
    }
    int16_t textWidth(const char *s, uint8_t font)
    {
        int16_t w = 0;
        for (; *s; s++) {
            const uint8_t c = (uint8_t)*s;
            if (c >= 32 && c < 128) w += pgm_read_byte((font == 4 ? widtbl_f32 : widtbl_f16) + c - 32);
        }
        return w;
    }

private:
    uint16_t _fg = 0xFFFF, _bg = 0xFFFF;

    // Draw one character of font 2 or 4 and return its advance.
    int16_t glyph(uint8_t c, int32_t x, int32_t y, uint8_t font)
    {
        if (c < 32 || c >= 128) return 0;
        c -= 32;
        const bool    big = font == 4;
        const int16_t w = pgm_read_byte((big ? widtbl_f32 : widtbl_f16) + c);
        const int16_t h = big ? chr_hgt_f32 : chr_hgt_f16;
        const uint8_t *src = big ? chrtbl_f32[c] : chrtbl_f16[c];

        static uint8_t bits[4 * 26];       // widest glyph is under 32 px
        const int16_t stride = (w + 7) / 8;
        memset(bits, 0, sizeof(bits));
        if (!big) {
            const int16_t srcStride = (w + 6) / 8;
            for (int16_t row = 0; row < h; row++)
                for (int16_t i = 0; i < srcStride; i++)
                    bits[row * stride + i] = pgm_read_byte(src + row * srcStride + i);
        } else {                            // run-length coded: top bit set = ink
            for (int32_t p = 0; p < (int32_t)w * h;) {
                const uint8_t run = pgm_read_byte(src++);
                for (int n = (run & 0x7F) + 1; n > 0; n--, p++)
                    if (run & 0x80) bits[(p / w) * stride + (p % w) / 8] |= 0x80 >> ((p % w) % 8);
            }
        }
        if (_fg == _bg) drawBitmap(x, y, bits, w, h, _fg);
        else            drawBitmap(x, y, bits, w, h, _fg, _bg);
        return w;
    }
};

extern PhoneTFT display;
extern RemoteTouchScreen ts;

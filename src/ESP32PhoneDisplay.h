#pragma once

// -----------------------------------------------------------------------------
//  ESP32PhoneDisplay — core graphics API
//
//  Drop-in replacement for Adafruit_GFX that renders on an iPhone over BLE,
//  WiFi, or any custom transport. Every drawing operation sends a single
//  compact binary command — no pixel decomposition for text, circles, etc.
//
//  This header has NO transport dependencies. Include the transport you need
//  separately:
//    #include <transport/BleTransport.h>    // NimBLE-Arduino required
//    #include <transport/WiFiTransport.h>   // AsyncTCP required
//
//  Usage:
//    BleTransport        transport;
//    ESP32PhoneDisplay   display(transport);
//
//    transport.begin();
//    display.begin(240, 320);
//    display.fillScreen(0x0000);
//    display.setCursor(10, 10);
//    display.setTextColor(0xFFFF);
//    display.print("Hello iPhone!");
//    display.flush();
//
//  Dependencies:
//    - Adafruit GFX Library (for GFXfont type only)
//    - GraphicsTransport.h (abstract base, included here)
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include <stdint.h>
#include <Adafruit_GFX.h>       // GFXfont type
#include "GraphicsTransport.h"
#include "GraphicsProtocol.h"
#include "Protocol.h"
#include <mutex>

// RGB565 colour type — same as Adafruit_GFX
using Color = uint16_t;

class ESP32PhoneDisplay : public Print
{
public:
    explicit ESP32PhoneDisplay(GraphicsTransport &transport);

    // ── System ────────────────────────────────────────────────────────────────
    // Call begin() once after the transport is connected.
    // w/h define the virtual display size in pixels.
    // The iPhone app scales to fill the screen — choose any resolution.
    void begin(uint16_t w, uint16_t h);

    // ── Display session ───────────────────────────────────────────────────────
    // close() — end session gracefully. Phone clears screen, resets title and
    // buttons. Call before begin() with new dimensions, or when sketch exits.
    void close();

    // setTitle() — set iPhone navigation bar title.
    // Empty string resets to transport default ("BLE Display" / "WiFi Display").
    // Persists across brief disconnects. Cleared by begin() or close().
    void setTitle(const char *title);

    // setButton1/2() — add or update a toolbar button on the iPhone nav bar.
    // Button1 always appears left of Button2 regardless of send order.
    // When pressed, iPhone sends BC_CMD_KEY1 / BC_CMD_KEY2 over back-channel.
    // clearButtons() removes all buttons. No per-button clear — use clearButtons()
    // then re-add any buttons you want to keep.
    // Persists across brief disconnects. Cleared by begin() or close().
    // A label is at most 8 characters (bytes of UTF-8); a longer one is cut.
    void setButton1(const char *label);
    void setButton2(const char *label);
    void clearButtons();

    // Fill screen with colour and reset cursor to (0,0)
    // fillScreen() — fill screen with colour, equivalent to Adafruit_GFX fillScreen()
    void fillScreen(Color color = 0x0000);

    // Push buffered commands — call at the end of each frame
    void flush();

    void setRotation(uint8_t r);      // 0–3, same as Adafruit_GFX
    void invertDisplay(bool invert);

    // ── Dimensions (after rotation) ───────────────────────────────────────────
    uint16_t width()  const;
    uint16_t height() const;

    // ── Pixels & Lines ────────────────────────────────────────────────────────
    void drawPixel(int16_t x, int16_t y, Color color);
    void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, Color color);
    void drawFastHLine(int16_t x, int16_t y, int16_t w, Color color);
    void drawFastVLine(int16_t x, int16_t y, int16_t h, Color color);

    // ── Rectangles ────────────────────────────────────────────────────────────
    void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, Color color);
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, Color color);
    void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color color);
    void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color color);

    // ── Circles & Triangles ───────────────────────────────────────────────────
    void drawCircle(int16_t x, int16_t y, int16_t r, Color color);
    void fillCircle(int16_t x, int16_t y, int16_t r, Color color);
    void drawTriangle(int16_t x0, int16_t y0,
                      int16_t x1, int16_t y1,
                      int16_t x2, int16_t y2, Color color);
    void fillTriangle(int16_t x0, int16_t y0,
                      int16_t x1, int16_t y1,
                      int16_t x2, int16_t y2, Color color);

    // ── Bitmaps ───────────────────────────────────────────────────────────────
    // 1-bit monochrome, compatible with Adafruit_GFX::drawBitmap()
    void drawBitmap(int16_t x, int16_t y,
                    const uint8_t *bitmap, int16_t w, int16_t h,
                    Color color);
    void drawBitmap(int16_t x, int16_t y,
                    const uint8_t *bitmap, int16_t w, int16_t h,
                    Color fg, Color bg);
    // 1-bit X11 bitmap (LSB first), like Adafruit_GFX::drawXBitmap()
    void drawXBitmap(int16_t x, int16_t y,
                     const uint8_t *bitmap, int16_t w, int16_t h, Color color);
    // RGB565 colour image, like Adafruit_GFX::drawRGBBitmap(); optional 1-bit mask (1 = draw).
    void drawRGBBitmap(int16_t x, int16_t y,
                       const uint16_t *bitmap, int16_t w, int16_t h);
    void drawRGBBitmap(int16_t x, int16_t y,
                       const uint16_t *bitmap, const uint8_t *mask, int16_t w, int16_t h);
    // 8-bit gray image. Shown as a true gray ramp (unlike Adafruit_GFX::drawGrayscaleBitmap,
    // which uses the 8-bit value itself as the colour).
    void drawGrayscaleBitmap(int16_t x, int16_t y,
                             const uint8_t *bitmap, int16_t w, int16_t h);

    // ── Text ──────────────────────────────────────────────────────────────────
    // Compatible with Adafruit_GFX text API. print()/println() work via write().
    void setCursor(int16_t x, int16_t y);
    void setTextColor(Color color);
    void setTextColor(Color fg, Color bg);
    void setTextSize(uint8_t size);
    void setTextWrap(bool wrap);
    void cp437(bool enable = true);
    // Any GFXfont, Adafruit's or your own.  The first time a font is used on a connection the
    // library asks the phone or browser whether it already keeps that font (an app with
    // GFX_CAP_FONT_CACHE keeps every font it was ever sent, across launches).  If it does, nothing
    // more is sent; if not, the font is sent (a few KB, once) and the app keeps it from then on.
    // After a display reconnects or joins, the same happens again.  The TFT draws it directly.
    // Asking waits for the answer: one round trip on the link, and at most setFontAskTimeout() for
    // an app that never answers (then the font is simply sent).  Call
    // setFont() from the sketch task (loop()), never from a transport callback.
    void setFont(const GFXfont *font);

    // Longest wait for the displays to answer the font question (default 1000 ms).  A display that
    // does not answer in time is not asked again until the next reconnect; its fonts are sent.
    // 0 = never ask: send every font on each connection, as without a font cache.
    void     setFontAskTimeout(uint32_t ms) { _fontAskMs = ms; }
    uint32_t fontAskTimeout() const         { return _fontAskMs; }

    // CRC-32 (zlib) of a GFXfont's first (u16 LE), last (u16 LE), yAdvance (u8), glyph table
    // (7 packed bytes per glyph) and glyph bitmaps.  It names the font: displays check sent fonts
    // with it and keep them by it.
    static uint32_t fontFingerprint(const GFXfont *font);

    // What setFont() did so far, for tests and Serial logs.
    struct FontStats {
        uint32_t asked    = 0;   // font questions sent
        uint32_t kept     = 0;   // fonts the displays already kept (cache hits: nothing sent)
        uint32_t sent     = 0;   // fonts sent (cache misses, or no cache)
        uint32_t timeouts = 0;   // questions some display did not answer in time
        uint32_t bytes    = 0;   // font data bytes sent
    };
    FontStats fontStats() const { return _fontStats; }
    void      resetFontStats()  { _fontStats = FontStats{}; }

    // What the connected display(s) declared (needs MultiTransport; see GFX_CAP_* in
    // Protocol.h).  protocolLevel() is major<<8|minor (0x0100 = 1.0).  displayCaps() is
    // GFX_CAPS_UNKNOWN (all bits set) until a display answers.  Commands a display says it
    // cannot show are skipped with a one-time warning.
    uint16_t protocolLevel() const;
    uint32_t displayCaps() const;
    bool     supports(uint32_t cap) const { return (displayCaps() & cap) == cap; }

    // ── Pixel readback, for tests that check themselves ───────────────────────
    // Ask the phone what it shows.  It answers from its picture at the size given to begin(), in
    // the current rotation, before the app scales it to the phone's screen, so pixel (x, y) is
    // your pixel (x, y) and lines up 1:1 with a GFXcanvas16 of the same size.  Both calls flush()
    // first and wait: the answer comes after everything drawn before it.  The rectangle may run
    // off the screen; pixels outside it read as 0, as GFXcanvas16::getPixel() does.
    //
    //   readChecksum()  CRC-32 of the rectangle; compare it with pixelChecksum() of what you
    //                   expect.  10 bytes each way, so it is cheap enough to run after every page.
    //   readPixels()    the rectangle's RGB565 pixels into buf (w*h values, row-major).  2 bytes a
    //                   pixel come back: over BLE a 320x240 screen takes a few seconds.
    //
    // timeoutMs is the longest wait for the next part of the answer.  Both return false on a
    // timeout, when the display cannot do it (an app without readback: see supports() and
    // GFX_CAP_READBACK) or has no picture yet (no begin()); the reason goes to Serial.  With
    // MultiTransport the first phone that answers is used; the attached TFT cannot be read.
    // Call from the sketch task (loop()), never from a transport callback.
    bool readChecksum(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t *crc,
                      uint32_t timeoutMs = 2000);
    bool readPixels(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t *buf,
                    uint32_t timeoutMs = 2000);

    // The checksum readChecksum() returns: CRC-32 (zlib) of RGB565 pixels as little-endian bytes.
    // The canvas version reads with getPixel(), so the canvas rotation counts and pixels outside
    // the canvas are 0, exactly like the phone's answer.
    static uint32_t pixelChecksum(const uint16_t *pixels, size_t count);
    static uint32_t pixelChecksum(GFXcanvas16 &canvas, int16_t x, int16_t y, int16_t w, int16_t h);

    // ── Which displays are connected, and which one to read ───────────────────
    // displays() fills list (up to max entries, longest connected first) and returns how many.
    // setReadSource() picks the display that readPixels(), readChecksum() and captureScreen()
    // read, by GfxDisplayInfo::id; 0 (the default) = the longest connected one that is showing and
    // can be read.  It returns false, and changes nothing, if there is no such display.  A display
    // that reconnects has a new id: a read from one that has gone fails.
    uint8_t  displays(GfxDisplayInfo *list, uint8_t max);
    bool     setReadSource(uint32_t id);
    uint32_t readSource() const     { return _readSource; }
    uint32_t lastReadSource() const { return _lastReadSource; }   // which one the last read used

    // ── Screen capture, for bug reports and docs ──────────────────────────────
    // captureScreen() reads the phone's picture (or a rectangle of it) and prints it to out,
    // usually Serial, as plain text lines that start with "GFXCAP".  Save the Serial output to a
    // file and run  python3 extras/tools/capture2png.py log.txt  to get <label>.png.  The other
    // lines in the log are skipped, so the capture can sit among the sketch's own prints.
    //
    // It reads a few rows at a time (about 4 KB of RAM whatever the size, so no PSRAM is needed)
    // and prints each row as it arrives.  w or h 0 = up to the right or bottom edge, so
    // captureScreen(Serial) is the whole screen.  label names the PNG (letters, digits, - and _;
    // anything else becomes _).  At the end it asks the phone for the rectangle's checksum: the
    // END line says CHANGED if the picture changed while it was being read.  Time: a 320x240
    // screen is 150 KB, so a few seconds over BLE plus about 17 s of Serial at 115200 baud (raise
    // the baud rate to go faster).  Returns false if a read fails; the END line then says FAILED
    // and capture2png.py still writes the rows that arrived.  Needs GFX_CAP_READBACK.
    bool captureScreen(Print &out, const char *label = nullptr,
                       int16_t x = 0, int16_t y = 0, int16_t w = 0, int16_t h = 0,
                       uint32_t timeoutMs = 3000);

    // The same text for a GFXcanvas16, e.g. what a self-test expected to see, so it can be put
    // beside the phone's capture.  Uses the canvas rotation; pixels outside the canvas are 0.
    static void captureCanvas(Print &out, GFXcanvas16 &canvas, const char *label = nullptr,
                              int16_t x = 0, int16_t y = 0, int16_t w = 0, int16_t h = 0);

    // Print interface — called by print()/println()
    size_t write(uint8_t c) override;

    // getTextBounds() — compute bounding box of a string without drawing.
    // Pure local arithmetic — no BLE commands sent. Handles both the built-in
    // 5×7 font and custom GFXfonts. Equivalent to Adafruit_GFX::getTextBounds()
    // so existing centering/layout code ports without changes.
    //
    // (x,y)          — cursor position at start of string
    // (x1,y1,w,h)    — tight bounding box of rendered text in pixels
    void getTextBounds(const char *str, int16_t x, int16_t y,
                       int16_t *x1, int16_t *y1, uint16_t *w, uint16_t *h);

private:
    GraphicsTransport &_transport;

    uint16_t        _baseW    = 0;
    uint16_t        _baseH    = 0;
    uint8_t         _rotation = 0;
    int16_t         _cursorX  = 0;
    int16_t         _cursorY  = 0;
    Color           _textColor   = 0xFFFF;
    Color           _textBgColor = 0x0000;
    uint8_t         _textSize = 1;
    bool            _wrap     = true;
    bool            _cp437    = false;
    const GFXfont  *_font     = nullptr;

    // Fonts in the displays' slots (see setFont()).  What the displays hold is known for one
    // fontEpoch() only: after a (re)connect every slot is FONT_UNKNOWN again.
    enum : uint8_t { FONT_UNKNOWN = 0, FONT_PRESENT = 1, FONT_MISSING = 2 };
    struct FontSlot {
        const GFXfont *font  = nullptr;
        uint32_t       fp    = 0;
        uint32_t       epoch = 0;      // fontEpoch() that state belongs to
        uint8_t        state = FONT_UNKNOWN;
    };
    FontSlot  _fontSlots[GFX_FONT_SLOTS];
    uint8_t   _fontNext  = 0;          // next slot to reuse when all are taken
    int8_t    _fontSlot  = -1;         // slot of the font in use, -1 = built-in font
    uint32_t  _downEpoch = 0;          // reconnects seen through canSend()
    bool      _linkDown  = true;
    uint32_t  _fontAskMs = 1000;
    uint32_t  _deafEpoch = 0;          // fontEpoch() in which a display did not answer...
    bool      _deaf      = false;      // ...so fonts are sent without asking until the next one
    FontStats _fontStats;

    // A font question waiting for its answers.  Written by the receive task under _askLock.
    struct FontAsk {
        bool     active   = false;
        uint8_t  id       = 0;
        uint32_t answered = 0;         // sources that answered
        uint8_t  have     = 0xFF;      // AND of their answers
    };
    FontAsk    _ask;
    std::mutex _askLock;
    uint8_t    _askId     = 0;
    bool       _askHooked = false;

    uint32_t _readSource = 0;          // setReadSource()
    uint32_t _lastReadSource = 0;
    uint32_t _captureSource = 0;       // the choice held for the whole of a capture
    bool     _readTargeted = false;    // the request in hand goes to a display known to answer it
    // Chooses the display to read; false (with the reason on Serial) if there is none.
    bool chooseReader(const char *what, GfxDisplayInfo &chosen);

    // Pixel readback in progress (see readPixels()).  Written by the receive task under _rdLock.
    struct ReadState {
        bool      active = false;      // a request is waiting for its answer
        bool      done   = false;      // the whole answer arrived (or an error did)
        uint8_t   id     = 0;
        uint8_t   cmd    = 0;          // BC_CMD_PIXEL_CHECKSUM or BC_CMD_PIXEL_DATA expected
        uint8_t   status = 0;          // BC_PIXEL_* from the display, or RD_* below
        int16_t   source = -1;         // display that answered first (-1 = none yet)
        uint32_t  crc    = 0;
        uint16_t *buf    = nullptr;
        uint32_t  total  = 0;          // pixels expected
        uint32_t  got    = 0;          // pixels received
        uint32_t  lastMs = 0;          // millis() of the last part
    };
    ReadState  _rd;
    std::mutex _rdLock;
    uint8_t    _rdId     = 0;
    bool       _rdHooked = false;
    bool readRect(uint8_t cmd, int16_t x, int16_t y, int16_t w, int16_t h,
                  uint16_t *buf, uint32_t *crc, uint32_t timeoutMs);
    void pixelReply(uint8_t source, uint8_t cmd, const uint8_t *p, size_t n);

    uint32_t fontEpoch();
    int      fontSlotFor(const GFXfont *font);
    uint8_t  fontState(int slot, uint32_t epoch) const;
    bool     fontStale(int slot);
    bool     ensureFont(int slot);
    void     askFonts(uint32_t epoch);
    uint32_t askableSources() const;
    void     fontReply(uint8_t source, const uint8_t *p, size_t n);
    void     sendFont(int slot);

    void sendCommand(uint8_t cmd, const void *payload, uint16_t payloadLen);
    void sendButton(uint8_t key, const char *label);
    void sendCommandWithTail(uint8_t cmd,
                             const void *fixed,  uint16_t fixedLen,
                             const void *tail,   uint16_t tailLen);
    // Like sendCommandWithTail but with two tails (used by the masked RGB bitmap).
    void sendCommandWithTails(uint8_t cmd,
                              const void *fixed, uint16_t fixedLen,
                              const void *t1,    uint16_t l1,
                              const void *t2,    uint16_t l2);

    // getTextBounds helper — advances (x,y) and expands bounding box per character.
    // Mirrors Adafruit_GFX::charBounds() using our local state instead of inheritance.
    void _charBoundsNative(uint8_t c, int16_t *x, int16_t *y,
                           int16_t *minX, int16_t *minY,
                           int16_t *maxX, int16_t *maxY);
};
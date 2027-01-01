// ESP32PhoneDisplay.cpp
#include "ESP32PhoneDisplay.h"
#include <algorithm>
#include "GraphicsProtocol.h"
#include "Protocol.h"
#include <string.h>
#include <Arduino.h>      // Serial (oversize-frame warning)

// Wire format:
//   [0]    0xA5 (magic)
//   [1..2] lenLE = number of bytes in (cmd + payload)
//   [3]    cmd
//   [4..]  payload

static constexpr uint8_t GFX_MAGIC = 0xA5;

static inline void putU16LE(uint8_t out[2], uint16_t v)
{
    out[0] = static_cast<uint8_t>(v & 0xFF);
    out[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

ESP32PhoneDisplay::ESP32PhoneDisplay(GraphicsTransport &transport)
    : _transport(transport) {}

// A frame must fit in GFX_MAX_FRAME_BYTES.  Anything bigger is dropped here, once, for every
// transport, with a warning (a transport would otherwise stall or overflow on it).
static bool frameTooBig(uint8_t cmd, uint32_t total)
{
    if (total <= GFX_MAX_FRAME_BYTES) return false;
    Serial.printf("[GFX] cmd 0x%02X frame of %u bytes exceeds the %u byte limit -- dropped\n",
                  cmd, (unsigned)total, (unsigned)GFX_MAX_FRAME_BYTES);
    return true;
}

// Capability a command needs from the display (0 = always allowed).  Only displays that
// ANSWERED the version query can refuse a command: until then, and on plain single
// transports, caps() is "unknown = everything allowed" and nothing changes.
static uint32_t capForCmd(uint8_t cmd)
{
    if (cmd >= GFX_CMD_DRAW_BITMAP     && cmd <= GFX_CMD_DRAW_BITMAP_FG)  return GFX_CAP_BITMAP_1BIT;
    if (cmd >= GFX_CMD_DRAW_RGB_BITMAP && cmd <= GFX_CMD_DRAW_GRAY_BITMAP) return GFX_CAP_BITMAP_RGB;
    switch (cmd) {
        case GFX_CMD_SET_FONT: case GFX_CMD_FONT_DEFINE: case GFX_CMD_FONT_CHUNK:
        case GFX_CMD_FONT_QUERY:                                       return GFX_CAP_FONTS;
        case GFX_CMD_SET_TITLE:                                        return GFX_CAP_TITLE;
        case GFX_CMD_CLEAR_BUTTONS: case GFX_CMD_ADD_BUTTON:           return GFX_CAP_KEYS;
        case GFX_CMD_TOUCH_BEGIN: case GFX_CMD_TOUCH_END: case GFX_CMD_TOUCH_DELAY: return GFX_CAP_TOUCH;
        case GFX_CMD_READ_CHECKSUM: case GFX_CMD_READ_PIXELS:          return GFX_CAP_READBACK;
        default:                                                       return 0;
    }
}

// True (and a one-time warning per feature) when the display set cannot show this command.
static bool unsupported(uint8_t cmd, const GraphicsTransport &t)
{
    uint32_t need = capForCmd(cmd);
    if (!need || (t.caps() & need)) return false;
    static uint32_t warned = 0;
    if (!(warned & need)) {
        warned |= need;
        Serial.printf("[GFX] cmd 0x%02X skipped: the connected display does not support it (feature 0x%02X)\n",
                      cmd, (unsigned)need);
    }
    return true;
}

uint16_t ESP32PhoneDisplay::protocolLevel() const { return _transport.protocolLevel(); }
uint32_t ESP32PhoneDisplay::displayCaps()   const { return _transport.caps(); }

void ESP32PhoneDisplay::sendCommand(uint8_t cmd, const void *payload, uint16_t payloadLen)
{
    const bool targeted = _readTargeted && (cmd == GFX_CMD_READ_CHECKSUM || cmd == GFX_CMD_READ_PIXELS);
    if (!targeted && unsupported(cmd, _transport)) return;     // one display's lack does not stop reading another
    if (frameTooBig(cmd, 4u + payloadLen)) return;
    const uint16_t len   = static_cast<uint16_t>(1 + payloadLen);
    const uint16_t total = static_cast<uint16_t>(3 + 1 + payloadLen);

    if (total <= 256) {
        uint8_t buf[256];
        buf[0] = GFX_MAGIC;
        putU16LE(&buf[1], len);
        buf[3] = cmd;
        if (payload && payloadLen)
            memcpy(&buf[4], payload, payloadLen);
        _transport.send(buf, total);
    } else {
        uint8_t *buf = (uint8_t *)malloc(total);
        if (!buf) return;
        buf[0] = GFX_MAGIC;
        putU16LE(&buf[1], len);
        buf[3] = cmd;
        if (payload && payloadLen)
            memcpy(&buf[4], payload, payloadLen);
        _transport.send(buf, total);
        free(buf);
    }
}

// A frame that arrives in several send() calls is not atomic: a transport's background task
// (WiFi ping, auto-flush) can slip its own bytes between the pieces and corrupt the stream.
// So the header and tails are gathered into ONE buffer and handed over in ONE send().
void ESP32PhoneDisplay::sendCommandWithTail(uint8_t cmd,
                                            const void *fixed, uint16_t fixedLen,
                                            const void *tail,  uint16_t tailLen)
{
    sendCommandWithTails(cmd, fixed, fixedLen, tail, tailLen, nullptr, 0);
}

void ESP32PhoneDisplay::sendCommandWithTails(uint8_t cmd,
                                             const void *fixed, uint16_t fixedLen,
                                             const void *t1,    uint16_t l1,
                                             const void *t2,    uint16_t l2)
{
    const uint32_t payloadLen = (uint32_t)fixedLen + l1 + l2;
    const uint32_t total      = 4 + payloadLen;               // magic + len(2) + cmd + payload
    if (unsupported(cmd, _transport)) return;
    if (frameTooBig(cmd, total)) return;                      // also guarantees it fits the 16-bit length field

    uint8_t *buf = (uint8_t *)malloc(total);
    if (!buf) return;
    buf[0] = GFX_MAGIC;
    putU16LE(&buf[1], static_cast<uint16_t>(1 + payloadLen));
    buf[3] = cmd;
    size_t o = 4;
    if (fixed && fixedLen) { memcpy(buf + o, fixed, fixedLen); o += fixedLen; }
    if (t1 && l1)          { memcpy(buf + o, t1, l1);          o += l1; }
    if (t2 && l2)          { memcpy(buf + o, t2, l2);          o += l2; }
    _transport.send(buf, static_cast<uint16_t>(o));
    free(buf);
}

// A real display attached to the transport (MultiTransport::add(tft)) gets every drawing call
// as a plain Adafruit_GFX call, in addition to the frame sent to the phones.
#define LOCAL_GFX(call) do { if (Adafruit_GFX *g_ = _transport.localDisplay()) g_->call; } while (0)

// Longest title sent to the display (characters).
#define GFX_MAX_TITLE_CHARS 128

// System
void ESP32PhoneDisplay::begin(uint16_t w, uint16_t h)
{
    GfxBeginPayload p{w, h};
    sendCommand(GFX_CMD_BEGIN, &p, sizeof(p));
    sendCommand(GFX_CMD_FLUSH, nullptr, 0);   // ensure BEGIN processed before subsequent commands
    _transport.flush();                        // wake drain task immediately
    _baseW = w; _baseH = h; _rotation = 0;
    if (Adafruit_GFX *g = _transport.localDisplay()) {
        if (g->width() != (int16_t)w || g->height() != (int16_t)h)
            Serial.printf("[GFX] begin(%u, %u) but the attached TFT is %d x %d: set its rotation, or pass its size\n",
                          (unsigned)w, (unsigned)h, (int)g->width(), (int)g->height());
    }
}

void ESP32PhoneDisplay::flush()
{
    sendCommand(GFX_CMD_FLUSH, nullptr, 0);
    _transport.flush();
}

void ESP32PhoneDisplay::close()
{
    sendCommand(GFX_CMD_FLUSH, nullptr, 0);         // flush any pending draws first
    _transport.flush();
    sendCommand(GFX_CMD_CLOSE_DISPLAY, nullptr, 0);
    _transport.flush();                              // ensure close goes out immediately
}

void ESP32PhoneDisplay::setTitle(const char *title)
{
    if (!title) title = "";
    size_t n = strlen(title);
    if (n > GFX_MAX_TITLE_CHARS) n = GFX_MAX_TITLE_CHARS;     // titles are one short line
    uint16_t len = (uint16_t)n;
    sendCommand(GFX_CMD_SET_TITLE,
                reinterpret_cast<const void*>(title), len);
}

// Sends ADD_BUTTON: keyCode(u8) labelLen(u8) label(utf8).  A longer label is cut, never in the
// middle of a UTF-8 character.
void ESP32PhoneDisplay::sendButton(uint8_t key, const char *label)
{
    if (!label) label = "";
    size_t n = strlen(label);
    if (n > GFX_MAX_BUTTON_CHARS) {
        n = GFX_MAX_BUTTON_CHARS;
        while (n > 0 && ((uint8_t)label[n] & 0xC0) == 0x80) n--;
    }
    uint8_t buf[2 + GFX_MAX_BUTTON_CHARS];
    buf[0] = key;
    buf[1] = (uint8_t)n;
    memcpy(&buf[2], label, n);
    sendCommand(GFX_CMD_ADD_BUTTON, buf, (uint16_t)(2 + n));
}

void ESP32PhoneDisplay::setButton1(const char *label) { sendButton(BC_CMD_KEY1, label); }
void ESP32PhoneDisplay::setButton2(const char *label) { sendButton(BC_CMD_KEY2, label); }


void ESP32PhoneDisplay::setRotation(uint8_t r)
{
    r &= 3; _rotation = r;
    GfxSetRotationPayload p{r};
    sendCommand(GFX_CMD_SET_ROTATION, &p, sizeof(p));
    LOCAL_GFX(setRotation(r));
}

void ESP32PhoneDisplay::invertDisplay(bool i)
{
    GfxInvertDisplayPayload p{static_cast<uint8_t>(i ? 1 : 0)};
    sendCommand(GFX_CMD_INVERT_DISPLAY, &p, sizeof(p));
    LOCAL_GFX(invertDisplay(i));
}

void ESP32PhoneDisplay::fillScreen(Color color)
{
    GfxClearPayload p{color};
    sendCommand(GFX_CMD_FILL_SCREEN, &p, sizeof(p));
    LOCAL_GFX(fillScreen(color));
}

uint16_t ESP32PhoneDisplay::width()  const { return (_rotation & 1) ? _baseH : _baseW; }
uint16_t ESP32PhoneDisplay::height() const { return (_rotation & 1) ? _baseW : _baseH; }

// Pixels & Lines
void ESP32PhoneDisplay::drawPixel(int16_t x, int16_t y, Color color)
{
    GfxDrawPixelPayload p{x, y, color};
    sendCommand(GFX_CMD_DRAW_PIXEL, &p, sizeof(p));
    LOCAL_GFX(drawPixel(x, y, color));
}

void ESP32PhoneDisplay::drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, Color color)
{
    GfxDrawLinePayload p{x0, y0, x1, y1, color};
    sendCommand(GFX_CMD_DRAW_LINE, &p, sizeof(p));
    LOCAL_GFX(drawLine(x0, y0, x1, y1, color));
}

void ESP32PhoneDisplay::drawFastHLine(int16_t x, int16_t y, int16_t w, Color color)
{
    GfxFastLinePayload p{x, y, w, color};
    sendCommand(GFX_CMD_DRAW_FAST_HLINE, &p, sizeof(p));
    LOCAL_GFX(drawFastHLine(x, y, w, color));
}

void ESP32PhoneDisplay::drawFastVLine(int16_t x, int16_t y, int16_t h, Color color)
{
    GfxFastLinePayload p{x, y, h, color};
    sendCommand(GFX_CMD_DRAW_FAST_VLINE, &p, sizeof(p));
    LOCAL_GFX(drawFastVLine(x, y, h, color));
}

// Rectangles
void ESP32PhoneDisplay::drawRect(int16_t x, int16_t y, int16_t w, int16_t h, Color color)
{
    GfxRectPayload p{x, y, w, h, color};
    sendCommand(GFX_CMD_DRAW_RECT, &p, sizeof(p));
    LOCAL_GFX(drawRect(x, y, w, h, color));
}

void ESP32PhoneDisplay::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, Color color)
{
    GfxRectPayload p{x, y, w, h, color};
    sendCommand(GFX_CMD_FILL_RECT, &p, sizeof(p));
    LOCAL_GFX(fillRect(x, y, w, h, color));
}

void ESP32PhoneDisplay::drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color color)
{
    GfxRoundRectPayload p{x, y, w, h, r, color};
    sendCommand(GFX_CMD_DRAW_ROUNDRECT, &p, sizeof(p));
    LOCAL_GFX(drawRoundRect(x, y, w, h, r, color));
}

void ESP32PhoneDisplay::fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color color)
{
    GfxRoundRectPayload p{x, y, w, h, r, color};
    sendCommand(GFX_CMD_FILL_ROUNDRECT, &p, sizeof(p));
    LOCAL_GFX(fillRoundRect(x, y, w, h, r, color));
}

// Circles & Triangles
void ESP32PhoneDisplay::drawCircle(int16_t x, int16_t y, int16_t r, Color color)
{
    GfxCirclePayload p{x, y, r, color};
    sendCommand(GFX_CMD_DRAW_CIRCLE, &p, sizeof(p));
    LOCAL_GFX(drawCircle(x, y, r, color));
}

void ESP32PhoneDisplay::fillCircle(int16_t x, int16_t y, int16_t r, Color color)
{
    GfxCirclePayload p{x, y, r, color};
    sendCommand(GFX_CMD_FILL_CIRCLE, &p, sizeof(p));
    LOCAL_GFX(fillCircle(x, y, r, color));
}

void ESP32PhoneDisplay::drawTriangle(int16_t x0, int16_t y0,
                                     int16_t x1, int16_t y1,
                                     int16_t x2, int16_t y2, Color color)
{
    GfxTrianglePayload p{x0, y0, x1, y1, x2, y2, color};
    sendCommand(GFX_CMD_DRAW_TRIANGLE, &p, sizeof(p));
    LOCAL_GFX(drawTriangle(x0, y0, x1, y1, x2, y2, color));
}

void ESP32PhoneDisplay::fillTriangle(int16_t x0, int16_t y0,
                                     int16_t x1, int16_t y1,
                                     int16_t x2, int16_t y2, Color color)
{
    GfxTrianglePayload p{x0, y0, x1, y1, x2, y2, color};
    sendCommand(GFX_CMD_FILL_TRIANGLE, &p, sizeof(p));
    LOCAL_GFX(fillTriangle(x0, y0, x1, y1, x2, y2, color));
}

// Bitmaps
// Large images are sent as horizontal strips so that no frame exceeds ~GFX_BITMAP_STRIP_BYTES of
// pixel data (transports buffer a few KB, BLE writes are small). Each strip is a self-contained
// command, so a partial image is never misinterpreted by the display.
#ifndef GFX_BITMAP_STRIP_BYTES
#define GFX_BITMAP_STRIP_BYTES 2048
#endif

static inline int stripRows(int bytesPerRow)
{
    int rows = GFX_BITMAP_STRIP_BYTES / (bytesPerRow > 0 ? bytesPerRow : 1);
    return rows < 1 ? 1 : rows;
}

void ESP32PhoneDisplay::drawBitmap(int16_t x, int16_t y,
                                   const uint8_t *bitmap,
                                   int16_t w, int16_t h, Color color)
{
    if (!bitmap || w <= 0 || h <= 0) return;
    LOCAL_GFX(drawBitmap(x, y, bitmap, w, h, color));
    const int bw = (w + 7) / 8, rows = stripRows(bw);
    for (int j = 0; j < h; j += rows) {
        const int n = (h - j < rows) ? (h - j) : rows;
#ifdef GFX_LEGACY_BITMAP
        // older displays only know 0x40, which carries no colour: use the text colour instead
        setTextColor(color);
        GfxBitmapPayload p{x, (int16_t)(y + j), w, (int16_t)n};
        sendCommandWithTail(GFX_CMD_DRAW_BITMAP, &p, sizeof(p), bitmap + (size_t)j * bw, (uint16_t)(n * bw));
#else
        GfxBitmapFgPayload p{x, (int16_t)(y + j), w, (int16_t)n, color};
        sendCommandWithTail(GFX_CMD_DRAW_BITMAP_FG, &p, sizeof(p), bitmap + (size_t)j * bw, (uint16_t)(n * bw));
#endif
    }
}

void ESP32PhoneDisplay::drawBitmap(int16_t x, int16_t y,
                                   const uint8_t *bitmap,
                                   int16_t w, int16_t h, Color fg, Color bg)
{
    if (!bitmap || w <= 0 || h <= 0) return;
    LOCAL_GFX(drawBitmap(x, y, bitmap, w, h, fg, bg));
    const int bw = (w + 7) / 8, rows = stripRows(bw);     // rows are padded to whole bytes, like Adafruit_GFX
    for (int j = 0; j < h; j += rows) {
        const int n = (h - j < rows) ? (h - j) : rows;
        GfxBitmapBgPayload p{x, (int16_t)(y + j), w, (int16_t)n, fg, bg};
        sendCommandWithTail(GFX_CMD_DRAW_BITMAP_BG, &p, sizeof(p), bitmap + (size_t)j * bw, (uint16_t)(n * bw));
    }
}

void ESP32PhoneDisplay::drawXBitmap(int16_t x, int16_t y,
                                    const uint8_t *bitmap,
                                    int16_t w, int16_t h, Color color)
{
    if (!bitmap || w <= 0 || h <= 0) return;
    LOCAL_GFX(drawXBitmap(x, y, bitmap, w, h, color));
    const int bw = (w + 7) / 8, rows = stripRows(bw);
    uint8_t *tmp = (uint8_t *)malloc((size_t)bw * rows);
    if (!tmp) return;
    for (int j = 0; j < h; j += rows) {
        const int n = (h - j < rows) ? (h - j) : rows;
        for (int k = 0; k < bw * n; k++) {                // X11 is LSB-first; the wire format is MSB-first
            uint8_t b = bitmap[(size_t)j * bw + k], r = 0;
            for (int i = 0; i < 8; i++) if (b & (1 << i)) r |= 0x80 >> i;
            tmp[k] = r;
        }
        GfxBitmapFgPayload p{x, (int16_t)(y + j), w, (int16_t)n, color};
        sendCommandWithTail(GFX_CMD_DRAW_BITMAP_FG, &p, sizeof(p), tmp, (uint16_t)(n * bw));
    }
    free(tmp);
}

void ESP32PhoneDisplay::drawRGBBitmap(int16_t x, int16_t y,
                                      const uint16_t *bitmap, int16_t w, int16_t h)
{
    if (!bitmap || w <= 0 || h <= 0 || 2 * (int32_t)w + 9 > 65535) return;
    LOCAL_GFX(drawRGBBitmap(x, y, const_cast<uint16_t *>(bitmap), w, h));
    const int rows = stripRows(2 * w);
    for (int j = 0; j < h; j += rows) {
        const int n = (h - j < rows) ? (h - j) : rows;
        GfxImagePayload p{x, (int16_t)(y + j), w, (int16_t)n};
        // ESP32 is little-endian, so the pixel array is already in wire order
        sendCommandWithTail(GFX_CMD_DRAW_RGB_BITMAP, &p, sizeof(p), bitmap + (size_t)j * w, (uint16_t)(2 * n * w));
    }
}

void ESP32PhoneDisplay::drawRGBBitmap(int16_t x, int16_t y,
                                      const uint16_t *bitmap, const uint8_t *mask,
                                      int16_t w, int16_t h)
{
    if (!mask) { drawRGBBitmap(x, y, bitmap, w, h); return; }
    if (!bitmap || w <= 0 || h <= 0) return;
    const int bw = (w + 7) / 8;
    if (bw + 2 * (int32_t)w + 9 > 65535) return;
    LOCAL_GFX(drawRGBBitmap(x, y, const_cast<uint16_t *>(bitmap), const_cast<uint8_t *>(mask), w, h));
    const int rows = stripRows(bw + 2 * w);
    for (int j = 0; j < h; j += rows) {
        const int n = (h - j < rows) ? (h - j) : rows;
        GfxImagePayload p{x, (int16_t)(y + j), w, (int16_t)n};
        sendCommandWithTails(GFX_CMD_DRAW_RGB_BITMAP_MASK, &p, sizeof(p),
                             mask + (size_t)j * bw, (uint16_t)(n * bw),
                             bitmap + (size_t)j * w, (uint16_t)(2 * n * w));
    }
}

void ESP32PhoneDisplay::drawGrayscaleBitmap(int16_t x, int16_t y,
                                            const uint8_t *bitmap, int16_t w, int16_t h)
{
    if (!bitmap || w <= 0 || h <= 0 || (int32_t)w + 9 > 65535) return;
    LOCAL_GFX(drawGrayscaleBitmap(x, y, bitmap, w, h));
    const int rows = stripRows(w);
    for (int j = 0; j < h; j += rows) {
        const int n = (h - j < rows) ? (h - j) : rows;
        GfxImagePayload p{x, (int16_t)(y + j), w, (int16_t)n};
        sendCommandWithTail(GFX_CMD_DRAW_GRAY_BITMAP, &p, sizeof(p), bitmap + (size_t)j * w, (uint16_t)(n * w));
    }
}

// Text
void ESP32PhoneDisplay::setCursor(int16_t x, int16_t y)
{
    _cursorX = x; _cursorY = y;
    GfxSetCursorPayload p{x, y};
    sendCommand(GFX_CMD_SET_CURSOR, &p, sizeof(p));
    LOCAL_GFX(setCursor(x, y));
}

void ESP32PhoneDisplay::setTextColor(Color color)
{
    _textColor = color;
    GfxSetTextColorPayload p{color};
    sendCommand(GFX_CMD_SET_TEXT_COLOR, &p, sizeof(p));
    LOCAL_GFX(setTextColor(color));
}

void ESP32PhoneDisplay::setTextColor(Color fg, Color bg)
{
    _textColor = fg; _textBgColor = bg;
    GfxSetTextColorBgPayload p{fg, bg};
    sendCommand(GFX_CMD_SET_TEXT_COLOR_BG, &p, sizeof(p));
    LOCAL_GFX(setTextColor(fg, bg));
}

void ESP32PhoneDisplay::setTextSize(uint8_t size)
{
    _textSize = size;
    GfxSetTextSizePayload p{size};
    sendCommand(GFX_CMD_SET_TEXT_SIZE, &p, sizeof(p));
    LOCAL_GFX(setTextSize(size));
}

void ESP32PhoneDisplay::setTextWrap(bool wrap)
{
    _wrap = wrap;
    GfxSetTextWrapPayload p{static_cast<uint8_t>(wrap ? 1 : 0)};
    sendCommand(GFX_CMD_SET_TEXT_WRAP, &p, sizeof(p));
    LOCAL_GFX(setTextWrap(wrap));
}

void ESP32PhoneDisplay::cp437(bool enable)
{
    _cp437 = enable;
    GfxCp437Payload p{static_cast<uint8_t>(enable ? 1 : 0)};
    sendCommand(GFX_CMD_CP437, &p, sizeof(p));
    LOCAL_GFX(cp437(enable));
}

void ESP32PhoneDisplay::setFont(const GFXfont *font)
{
    _font = font;
    uint16_t id = 0;
    if (font) {
        _fontSlot = (int8_t)fontSlotFor(font);
        ensureFont(_fontSlot);
        id = (uint16_t)(_fontSlot + 1);
    } else {
        _fontSlot = -1;
    }
    GfxSetFontPayload p{id};
    sendCommand(GFX_CMD_SET_FONT, &p, sizeof(p));
    LOCAL_GFX(setFont(font));
}

// ── Sending fonts ──────────────────────────────────────────────────────────────
//
// GFXfont data is read directly (ESP32 has no separate PROGMEM space, as in _charBoundsNative).
// The ESP holds every font the sketch uses (the TFT needs it), so the phone and the browser get it
// from here: nothing is built into the app or the web page, and no sketch grows.
//
// The first time a font is needed on a connection, the library asks the displays whether they
// already keep it (FONT_QUERY; apps with GFX_CAP_FONT_CACHE keep every font they receive, by
// fingerprint, across launches).  A display that keeps it puts it in the slot at once.  Only when
// some display lacks it is the font sent, in GFX_FONT_CHUNK_BYTES pieces.

// Changes whenever a display (re)connects.  linkEpoch() comes from the transport; transports that
// do not track it (custom ones) are covered by watching canSend() go false and true again.
uint32_t ESP32PhoneDisplay::fontEpoch()
{
    if (!_transport.canSend())  _linkDown = true;
    else if (_linkDown)         { _linkDown = false; _downEpoch++; }
    return _transport.linkEpoch() + _downEpoch;
}

static void crcAdd(uint32_t &crc, uint8_t b)
{
    crc ^= b;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
}

// GFXfont does not store the bitmap length: it ends with the furthest glyph.
static uint32_t fontBitmapBytes(const GFXfont *f)
{
    uint32_t len = 0;
    const GFXglyph *g = f->glyph;
    for (uint32_t i = 0; f->last >= f->first && i <= (uint32_t)(f->last - f->first); i++) {
        uint32_t end = g[i].bitmapOffset + ((uint32_t)g[i].width * g[i].height + 7) / 8;
        if (end > len) len = end;
    }
    return len;
}

uint32_t ESP32PhoneDisplay::fontFingerprint(const GFXfont *f)
{
    if (!f) return 0;
    uint32_t crc = 0xFFFFFFFFu;
    uint16_t first = f->first, last = f->last;
    crcAdd(crc, first & 0xFF); crcAdd(crc, first >> 8);
    crcAdd(crc, last & 0xFF);  crcAdd(crc, last >> 8);
    crcAdd(crc, f->yAdvance);
    const GFXglyph *g = f->glyph;
    for (uint32_t i = 0; last >= first && i <= (uint32_t)(last - first); i++) {
        uint16_t o = g[i].bitmapOffset;
        crcAdd(crc, o & 0xFF); crcAdd(crc, o >> 8);
        crcAdd(crc, g[i].width);
        crcAdd(crc, g[i].height);
        crcAdd(crc, g[i].xAdvance);
        crcAdd(crc, (uint8_t)g[i].xOffset);
        crcAdd(crc, (uint8_t)g[i].yOffset);
    }
    const uint8_t *bm = f->bitmap;
    for (uint32_t i = 0, n = fontBitmapBytes(f); i < n; i++) crcAdd(crc, bm[i]);
    return ~crc;
}

// The slot for a font: the same pointer, else the same contents (each .cpp that includes a font
// header has its own copy of it), else a free slot, else the next one round robin (never the one in
// use).  Reusing a slot only means that font is asked about (or sent) again if it comes back.
int ESP32PhoneDisplay::fontSlotFor(const GFXfont *font)
{
    for (int i = 0; i < GFX_FONT_SLOTS; i++) if (_fontSlots[i].font == font) return i;
    uint32_t fp = fontFingerprint(font);
    for (int i = 0; i < GFX_FONT_SLOTS; i++) {
        if (_fontSlots[i].font && _fontSlots[i].fp == fp) { _fontSlots[i].font = font; return i; }
    }
    int s = -1;
    for (int i = 0; i < GFX_FONT_SLOTS && s < 0; i++) if (!_fontSlots[i].font) s = i;
    if (s < 0) {
        s = _fontNext;
        if (s == _fontSlot) s = (s + 1) % GFX_FONT_SLOTS;
        _fontNext = (uint8_t)((s + 1) % GFX_FONT_SLOTS);
    }
    _fontSlots[s] = FontSlot{};
    _fontSlots[s].font = font;
    _fontSlots[s].fp   = fp;
    return s;
}

uint8_t ESP32PhoneDisplay::fontState(int slot, uint32_t epoch) const
{
    const FontSlot &s = _fontSlots[slot];
    return (s.font && s.epoch == epoch) ? s.state : (uint8_t)FONT_UNKNOWN;
}

// True when the displays may not have this slot's font: never sent or found, or a display has
// (re)connected since.  False while nothing is connected, unless the transport records for displays
// that join later: then the font belongs in the recording.
bool ESP32PhoneDisplay::fontStale(int slot)
{
    if (slot < 0) return false;
    uint32_t e = fontEpoch();
    if (!_transport.canSend() && !_transport.keepsHistory()) return false;
    return fontState(slot, e) != FONT_PRESENT;
}

// Make sure every display has the slot's font: ask first (once per connection), send if needed.
// Returns true if anything went to the displays.
bool ESP32PhoneDisplay::ensureFont(int slot)
{
    if (!fontStale(slot)) return false;
    uint32_t e = fontEpoch();
    if (fontState(slot, e) == FONT_UNKNOWN) askFonts(e);
    if (fontState(slot, e) != FONT_PRESENT) sendFont(slot);
    return true;
}

// Sources worth asking: connected, with a back channel, and not known to lack a font cache.
uint32_t ESP32PhoneDisplay::askableSources() const
{
    uint32_t all = _transport.replySources(), m = 0;
    for (uint8_t i = 0; i < 32; i++) {
        if (!(all & (1u << i))) continue;
        uint32_t c = _transport.sourceCaps(i);
        if (c == GFX_CAPS_UNKNOWN || (c & GFX_CAP_FONT_CACHE)) m |= 1u << i;
    }
    return m;
}

// Runs in the transport's receive task.
void ESP32PhoneDisplay::fontReply(uint8_t source, const uint8_t *p, size_t n)
{
    std::lock_guard<std::mutex> g(_askLock);
    if (!_ask.active || n < BC_FONT_HAVE_PAYLOAD_LEN || p[0] != _ask.id || source >= 32) return;
    if (_ask.answered & (1u << source)) return;           // answered already
    _ask.answered |= 1u << source;
    _ask.have &= p[1];
}

// Ask the displays which of the slots' fonts they keep, for every slot whose state is not known
// in this epoch, and mark each slot FONT_PRESENT (all displays keep it, and have put it in the
// slot) or FONT_MISSING (send it).  Waits for every display that could answer.
void ESP32PhoneDisplay::askFonts(uint32_t epoch)
{
    uint8_t slots[GFX_FONT_SLOTS];
    uint8_t n = 0;
    for (int i = 0; i < GFX_FONT_SLOTS; i++)
        if (_fontSlots[i].font && fontState(i, epoch) == FONT_UNKNOWN) slots[n++] = (uint8_t)i;
    if (!n) return;

    auto markAll = [&](uint8_t have) {
        for (uint8_t k = 0; k < n; k++) {
            FontSlot &s = _fontSlots[slots[k]];
            s.epoch = epoch;
            s.state = (have & (1u << k)) ? FONT_PRESENT : FONT_MISSING;
            if (s.state == FONT_PRESENT) _fontStats.kept++;
        }
    };

    // Nobody to ask (no back channel, apps without a font cache, a display that did not answer
    // earlier on this connection, displays that cannot draw fonts, or asking turned off): every
    // font is sent.
    if (!_fontAskMs || (_deaf && _deafEpoch == epoch) || !(_transport.caps() & GFX_CAP_FONTS) ||
        !askableSources()) { markAll(0); return; }

    if (!_askHooked) {
        _askHooked = true;
        _transport.onFontReply([this](uint8_t s, const uint8_t *p, size_t len) { fontReply(s, p, len); });
    }

    uint8_t buf[sizeof(GfxFontQueryPayload) + GFX_FONT_SLOTS * sizeof(GfxFontQueryItem)];
    GfxFontQueryPayload h;
    {
        std::lock_guard<std::mutex> g(_askLock);
        if (++_askId == 0) _askId = 1;
        _ask = FontAsk{};
        _ask.active = true;
        _ask.id     = _askId;
        h = GfxFontQueryPayload{ _askId, n };
    }
    memcpy(buf, &h, sizeof(h));
    for (uint8_t k = 0; k < n; k++) {
        GfxFontQueryItem it{ (uint8_t)(slots[k] + 1), _fontSlots[slots[k]].fp };
        memcpy(buf + sizeof(h) + k * sizeof(it), &it, sizeof(it));
    }
    sendCommand(GFX_CMD_FONT_QUERY, buf, (uint16_t)(sizeof(h) + n * sizeof(GfxFontQueryItem)));
    _transport.flush();
    _fontStats.asked++;

    // Wait until every display that could answer has.  A display whose version answer arrives
    // meanwhile without GFX_CAP_FONT_CACHE stops being waited for (it lacks every font).
    const uint32_t t0 = millis();
    bool timedOut = false;
    uint32_t answered;
    uint8_t  have;
    while (true) {
        {
            std::lock_guard<std::mutex> g(_askLock);
            answered = _ask.answered;
            have     = _ask.have;
        }
        if (!(askableSources() & ~answered)) break;
        if (millis() - t0 >= _fontAskMs) { timedOut = true; break; }
        delay(1);
    }
    {
        std::lock_guard<std::mutex> g(_askLock);
        _ask.active = false;                              // late answers are ignored from here on
    }

    // A connected display that did not answer (timeout, or no font cache) lacks every font.
    if (!answered || (_transport.replySources() & ~answered)) have = 0;
    if (timedOut) {
        _fontStats.timeouts++;
        _deaf = true; _deafEpoch = epoch;
        Serial.printf("[GFX] fonts: no answer from a display for %u ms -- sending fonts without asking until it reconnects\n",
                      (unsigned)_fontAskMs);
    }
    markAll(have);
}

void ESP32PhoneDisplay::sendFont(int slot)
{
    FontSlot &s = _fontSlots[slot];
    const GFXfont  *f     = s.font;
    const uint16_t  first = f->first;
    const uint16_t  last  = f->last;
    const GFXglyph *g     = f->glyph;
    const uint8_t  *bm    = f->bitmap;
    const uint16_t  n     = (last >= first) ? (uint16_t)(last - first + 1) : 0;
    const uint32_t  epoch = fontEpoch();      // a display joining during the send gets it again
    const uint32_t  bmLen = fontBitmapBytes(f);

    GfxFontDefinePayload d{ (uint8_t)(slot + 1), s.fp, first, last,
                            (uint8_t)f->yAdvance, n, bmLen };
    sendCommand(GFX_CMD_FONT_DEFINE, &d, sizeof(d));

    const uint32_t total = 7u * n + bmLen;
    uint8_t *buf = (uint8_t *)malloc(sizeof(GfxFontChunkPayload) + GFX_FONT_CHUNK_BYTES);
    if (!buf) return;                                      // not marked present: tried again later
    for (uint32_t off = 0; off < total; ) {
        uint32_t len = total - off;
        if (len > GFX_FONT_CHUNK_BYTES) len = GFX_FONT_CHUNK_BYTES;
        GfxFontChunkPayload h{ (uint8_t)(slot + 1), off };
        memcpy(buf, &h, sizeof(h));
        uint8_t *p = buf + sizeof(h);
        for (uint32_t k = off; k < off + len; k++) {
            if (k < 7u * n) {
                const GFXglyph *q = &g[k / 7];
                switch (k % 7) {
                    case 0: *p++ = q->bitmapOffset & 0xFF; break;
                    case 1: *p++ = q->bitmapOffset >> 8;   break;
                    case 2: *p++ = q->width;    break;
                    case 3: *p++ = q->height;   break;
                    case 4: *p++ = q->xAdvance; break;
                    case 5: *p++ = (uint8_t)q->xOffset; break;
                    default: *p++ = (uint8_t)q->yOffset; break;
                }
            } else {
                *p++ = bm[k - 7u * n];
            }
        }
        sendCommand(GFX_CMD_FONT_CHUNK, buf, (uint16_t)(sizeof(h) + len));
        off += len;
    }
    free(buf);
    s.epoch = epoch;
    s.state = FONT_PRESENT;
    _fontStats.sent++;
    _fontStats.bytes += total;
}

void ESP32PhoneDisplay::clearButtons()
{
    sendCommand(GFX_CMD_CLEAR_BUTTONS, nullptr, 0);
}

size_t ESP32PhoneDisplay::write(uint8_t c)
{
    // A display that (re)connected since setFont() may not have the font: ask, send it if needed,
    // and select it
    // again, without the baseline move a real setFont() makes (the cursor is already in place).
    if (_fontSlot >= 0 && fontStale(_fontSlot)) {
        ensureFont(_fontSlot);
        GfxSetFontPayload p{ (uint16_t)((_fontSlot + 1) | GFX_FONT_ID_RESTORE) };
        sendCommand(GFX_CMD_SET_FONT, &p, sizeof(p));
    }
    GfxWriteCharPayload p{c};
    sendCommand(GFX_CMD_WRITE_CHAR, &p, sizeof(p));
    LOCAL_GFX(write(c));
    return 1;
}

// ── Text bounds ───────────────────────────────────────────────────────────────
//
// getTextBounds() and _charBoundsNative() are pure local arithmetic —
// no commands are sent to the phone. They mirror Adafruit_GFX::getTextBounds()
// and Adafruit_GFX::charBounds() exactly, using our locally tracked state
// (_textSize, _font, _wrap, _baseW) instead of Adafruit_GFX inheritance.
//
// This lets native ESP32PhoneDisplay sketches compute text layout (centering,
// background clearing) identically to Adafruit_GFX sketches without pulling
// in the compat layer.

void ESP32PhoneDisplay::_charBoundsNative(uint8_t c,
                                           int16_t *x,    int16_t *y,
                                           int16_t *minX, int16_t *minY,
                                           int16_t *maxX, int16_t *maxY)
{
    if (_font) {
        // ── GFXfont — per-glyph metrics ───────────────────────────────────────
        if (c == '\n') {
            *x  = 0;
            *y += (int16_t)_font->yAdvance * _textSize;
        } else if (c != '\r') {
            uint8_t first = _font->first;
            uint8_t last  = _font->last;
            if (c >= first && c <= last) {
                GFXglyph *g  = &_font->glyph[c - first];
                int16_t   xa = (int16_t)g->xAdvance * _textSize;
                // Wrap before measuring so bounds reflect post-wrap position
                if (_wrap && (*x + xa) >= (int16_t)_baseW) {
                    *x  = 0;
                    *y += (int16_t)_font->yAdvance * _textSize;
                }
                int16_t x1 = *x + (int16_t)g->xOffset * _textSize;
                int16_t y1 = *y + (int16_t)g->yOffset * _textSize;
                int16_t x2 = x1  + (int16_t)g->width   * _textSize - 1;
                int16_t y2 = y1  + (int16_t)g->height  * _textSize - 1;
                if (x1 < *minX) *minX = x1;
                if (y1 < *minY) *minY = y1;
                if (x2 > *maxX) *maxX = x2;
                if (y2 > *maxY) *maxY = y2;
                *x += xa;
            }
        }
    } else {
        // ── Built-in 5×7 font — fixed metrics ────────────────────────────────
        // Each character cell is 6×8 at textSize=1 (5px glyph + 1px gap wide,
        // 7px glyph + 1px gap tall). Bounding box expands to cover full cell.
        if (c == '\n') {
            *x  = 0;
            *y += _textSize * 8;
        } else if (c != '\r') {
            if (_wrap && (*x + _textSize * 6) > (int16_t)_baseW) {
                *x  = 0;
                *y += _textSize * 8;
            }
            int16_t x2 = *x + _textSize * 6 - 1;
            int16_t y2 = *y + _textSize * 8 - 1;
            if (*x  < *minX) *minX = *x;
            if (*y  < *minY) *minY = *y;
            if (x2  > *maxX) *maxX = x2;
            if (y2  > *maxY) *maxY = y2;
            *x += _textSize * 6;
        }
    }
}

void ESP32PhoneDisplay::getTextBounds(const char *str, int16_t x, int16_t y,
                                       int16_t *x1, int16_t *y1,
                                       uint16_t *w,  uint16_t *h)
{
    // Initialise outputs
    *x1 = x; *y1 = y; *w = *h = 0;

    if (!str || !*str) return;

    // Scan string — cx/cy track the running cursor, min/max track the envelope
    int16_t cx = x, cy = y;
    int16_t minX = 0x7FFF, minY = 0x7FFF;
    int16_t maxX = -1,     maxY = -1;

    uint8_t c;
    while ((c = (uint8_t)*str++) != '\0') {
        _charBoundsNative(c, &cx, &cy, &minX, &minY, &maxX, &maxY);
    }

    if (maxX >= minX) { *x1 = minX; *w = (uint16_t)(maxX - minX + 1); }
    if (maxY >= minY) { *y1 = minY; *h = (uint16_t)(maxY - minY + 1); }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Pixel readback
// ─────────────────────────────────────────────────────────────────────────────

// Local status codes, beside the display's BC_PIXEL_* (0..2).
static constexpr uint8_t RD_TIMEOUT  = 0xF0;
static constexpr uint8_t RD_LOST     = 0xF1;    // a part of the pixels went missing

static constexpr uint32_t RD_MAX_PIXELS = 1u << 20;   // the app answers at most this many

uint32_t ESP32PhoneDisplay::pixelChecksum(const uint16_t *pixels, size_t count)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; pixels && i < count; i++) {
        crcAdd(crc, pixels[i] & 0xFF);
        crcAdd(crc, pixels[i] >> 8);
    }
    return ~crc;
}

uint32_t ESP32PhoneDisplay::pixelChecksum(GFXcanvas16 &canvas, int16_t x, int16_t y, int16_t w, int16_t h)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (int32_t j = 0; j < h; j++) {
        for (int32_t i = 0; i < w; i++) {
            int32_t px = x + i, py = y + j;
            uint16_t v = 0;                                   // outside: 0, like the phone
            if (px >= 0 && py >= 0 && px < canvas.width() && py < canvas.height())
                v = canvas.getPixel((int16_t)px, (int16_t)py);
            crcAdd(crc, v & 0xFF);
            crcAdd(crc, v >> 8);
        }
    }
    return ~crc;
}

bool ESP32PhoneDisplay::readChecksum(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t *crc,
                                     uint32_t timeoutMs)
{
    return readRect(GFX_CMD_READ_CHECKSUM, x, y, w, h, nullptr, crc, timeoutMs);
}

bool ESP32PhoneDisplay::readPixels(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t *buf,
                                   uint32_t timeoutMs)
{
    return readRect(GFX_CMD_READ_PIXELS, x, y, w, h, buf, nullptr, timeoutMs);
}

// Runs in the transport's receive task.
void ESP32PhoneDisplay::pixelReply(uint8_t source, uint8_t cmd, const uint8_t *p, size_t n)
{
    std::lock_guard<std::mutex> g(_rdLock);
    ReadState &r = _rd;
    if (!r.active || r.done || cmd != r.cmd || n < 2 || p[0] != r.id) return;   // stale or not ours
    if (r.source < 0) r.source = source;
    else if (r.source != source) return;                // a second display answering: ignore it
    r.lastMs = millis();

    if (p[1] != BC_PIXEL_OK) { r.status = p[1]; r.done = true; return; }

    if (cmd == BC_CMD_PIXEL_CHECKSUM) {
        if (n < 6) return;
        r.crc = (uint32_t)p[2] | ((uint32_t)p[3] << 8) | ((uint32_t)p[4] << 16) | ((uint32_t)p[5] << 24);
        r.status = BC_PIXEL_OK;
        r.done   = true;
        return;
    }

    // BC_CMD_PIXEL_DATA: offset(u32) then pixels, in order.
    if (n < 6) return;
    uint32_t off   = (uint32_t)p[2] | ((uint32_t)p[3] << 8) | ((uint32_t)p[4] << 16) | ((uint32_t)p[5] << 24);
    uint32_t count = (uint32_t)(n - 6) / 2;
    if (off != r.got || off + count > r.total) { r.status = RD_LOST; r.done = true; return; }
    const uint8_t *px = p + 6;
    for (uint32_t i = 0; i < count; i++)
        r.buf[off + i] = (uint16_t)px[2 * i] | ((uint16_t)px[2 * i + 1] << 8);
    r.got += count;
    if (r.got == r.total) { r.status = BC_PIXEL_OK; r.done = true; }
}

uint8_t ESP32PhoneDisplay::displays(GfxDisplayInfo *list, uint8_t max)
{
    GfxDisplayInfo d[GFX_MAX_DISPLAYS];
    const uint8_t n = _transport.displays(d, GFX_MAX_DISPLAYS);
    // Longest connected first; ids settle a tie, as they count up.
    std::sort(d, d + n, [](const GfxDisplayInfo &a, const GfxDisplayInfo &b) {
        return a.connectedMs != b.connectedMs ? a.connectedMs > b.connectedMs : a.id < b.id;
    });
    // Two transports can each have a "number 1" at one address: give the later one a free number.
    bool shared[GFX_MAX_DISPLAYS] = {};
    for (uint8_t i = 0; i < n; i++)
        for (uint8_t k = 0; k < i; k++) {
            if (strcmp(d[i].name, d[k].name)) continue;
            shared[i] = shared[k] = true;
            if (d[i].number == d[k].number) { d[i].number++; k = (uint8_t)-1; }   // look again
        }
    for (uint8_t i = 0; i < n; i++)
        if (shared[i]) {
            const size_t at = strlen(d[i].name);
            snprintf(d[i].name + at, sizeof(d[i].name) - at, " (%u)", (unsigned)d[i].number);
        }
    const uint8_t out = n < max ? n : max;
    for (uint8_t i = 0; i < out; i++) list[i] = d[i];
    return out;
}

bool ESP32PhoneDisplay::setReadSource(uint32_t id)
{
    if (id) {
        GfxDisplayInfo d[GFX_MAX_DISPLAYS];
        const uint8_t n = displays(d, GFX_MAX_DISPLAYS);
        uint8_t i = 0;
        while (i < n && d[i].id != id) i++;
        if (i == n) return false;
    }
    _readSource = id;
    return true;
}

bool ESP32PhoneDisplay::chooseReader(const char *what, GfxDisplayInfo &chosen)
{
    GfxDisplayInfo d[GFX_MAX_DISPLAYS];
    const uint8_t n = displays(d, GFX_MAX_DISPLAYS);
    const uint32_t want = _captureSource ? _captureSource : _readSource;
    if (want) {
        for (uint8_t i = 0; i < n; i++) {
            if (d[i].id != want) continue;
            if (!d[i].canCapture) {
                Serial.printf("[GFX] %s: display %u (%s) cannot be read\n", what, (unsigned)want, d[i].name);
                return false;
            }
            chosen = d[i];
            return true;
        }
        Serial.printf("[GFX] %s: display %u has disconnected\n", what, (unsigned)want);
        return false;
    }
    for (int visible = 1; visible >= 0; visible--)
        for (uint8_t i = 0; i < n; i++)
            if (d[i].canCapture && (!visible || d[i].visible)) { chosen = d[i]; return true; }
    if (!n && supports(GFX_CAP_READBACK)) { chosen = GfxDisplayInfo(); return true; }   // a transport that lists none
    Serial.printf("[GFX] %s: the connected display has no pixel readback (update the app)\n", what);
    return false;
}

bool ESP32PhoneDisplay::readRect(uint8_t cmd, int16_t x, int16_t y, int16_t w, int16_t h,
                                 uint16_t *buf, uint32_t *crc, uint32_t timeoutMs)
{
    const char *what = (cmd == GFX_CMD_READ_CHECKSUM) ? "readChecksum" : "readPixels";
    if (w <= 0 || h <= 0 || (uint32_t)w * (uint32_t)h > RD_MAX_PIXELS ||
        (cmd == GFX_CMD_READ_PIXELS ? !buf : !crc)) {
        Serial.printf("[GFX] %s: bad rectangle %d x %d or no buffer\n", what, (int)w, (int)h);
        return false;
    }
    if (!_transport.canSend()) {
        Serial.printf("[GFX] %s: no display connected\n", what);
        return false;
    }
    GfxDisplayInfo target;
    if (!chooseReader(what, target)) return false;
    _lastReadSource = target.id;
    _transport.setReader(target.id);
    if (!_rdHooked) {
        _rdHooked = true;
        _transport.onPixelReply([this](uint8_t s, uint8_t c, const uint8_t *p, size_t n) { pixelReply(s, c, p, n); });
    }

    flush();                                            // everything drawn so far goes first

    GfxReadRectPayload req;
    {
        std::lock_guard<std::mutex> g(_rdLock);
        if (++_rdId == 0) _rdId = 1;
        _rd        = ReadState{};
        _rd.active = true;
        _rd.id     = _rdId;
        _rd.cmd    = (cmd == GFX_CMD_READ_CHECKSUM) ? BC_CMD_PIXEL_CHECKSUM : BC_CMD_PIXEL_DATA;
        _rd.buf    = buf;
        _rd.total  = (uint32_t)w * (uint32_t)h;
        _rd.lastMs = millis();
        req = GfxReadRectPayload{ _rdId, x, y, w, h };
    }
    _readTargeted = target.id != 0;
    sendCommand(cmd, &req, sizeof(req));
    _readTargeted = false;
    _transport.flush();

    // Wait for the answer.  The clock restarts with every part that arrives.
    while (true) {
        {
            std::lock_guard<std::mutex> g(_rdLock);
            if (_rd.done) break;
            if (millis() - _rd.lastMs >= timeoutMs) { _rd.status = RD_TIMEOUT; break; }
        }
        delay(1);
    }

    uint8_t  status;
    uint32_t got, total, sum;
    {
        std::lock_guard<std::mutex> g(_rdLock);
        _rd.active = false;                             // late parts are ignored from here on
        status = _rd.status; got = _rd.got; total = _rd.total; sum = _rd.crc;
    }

    switch (status) {
        case BC_PIXEL_OK:
            if (crc) *crc = sum;
            return true;
        case BC_PIXEL_NO_SURFACE:
            Serial.printf("[GFX] %s: the display has no picture yet (call begin() first)\n", what); break;
        case BC_PIXEL_BAD_RECT:
            Serial.printf("[GFX] %s: the display refused the rectangle %d,%d %d x %d\n", what, (int)x, (int)y, (int)w, (int)h); break;
        case RD_TIMEOUT:
            Serial.printf("[GFX] %s: no answer from the display for %u ms (%u of %u pixels)\n", what,
                          (unsigned)timeoutMs, (unsigned)got, (unsigned)total); break;
        case RD_LOST:
            Serial.printf("[GFX] %s: part of the answer went missing after %u of %u pixels\n", what,
                          (unsigned)got, (unsigned)total); break;
        default:
            Serial.printf("[GFX] %s: the display answered with error %u\n", what, (unsigned)status); break;
    }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Screen capture (text that extras/tools/capture2png.py turns into a PNG)
// ─────────────────────────────────────────────────────────────────────────────
//
//   GFXCAP BEGIN 2 <label> <x> <y> <w> <h>
//   GFXCAP P <row> <pixel> <base64 of RGB565 pixels from there, little-endian>    (row 0 first)
//   GFXCAP END <crc32, 8 hex digits> OK|CHANGED|FAILED
//
// The CRC is pixelChecksum() of the pixels printed.  A row is several short lines, so that each
// fits the Serial transmit buffer (256 bytes on the S3's USB, 128 on a UART): a line is written
// whole, once there is room for it.  Lines say where they go, so the converter notices a loss.

static constexpr uint32_t CAP_BAND_BYTES = 4096;      // most RAM a capture uses for pixels

static void capLabel(char *dst, size_t n, const char *label)
{
    const char *s = (label && *label) ? label : "screen";
    size_t i = 0;
    for (; s[i] && i + 1 < n; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        dst[i] = ok ? c : '_';
    }
    dst[i] = 0;
}

static constexpr int16_t CAP_PIECE  = 30;     // pixels on a line: at most about 100 characters
static constexpr size_t  CAP_LINE   = 128;
static constexpr uint32_t CAP_ROOM_MS = 200;  // longest wait for room before writing anyway
static constexpr uint32_t CAP_SPARE_MS = 20;  // longest wait for room to spare as well

// Writes one line in one call, waiting first until the port says it has room for it, and if it can
// for half the buffer besides, which is left for whatever else is printing.
// A Print that never says (availableForWrite() 0) is simply written to.
struct CapOut {
    Print  &out;
    bool    paced    = false;
    int     size     = 0;                     // most room seen: the buffer's size
    uint8_t timeouts = 0;                     // in a row; after 3 (nobody is reading) stop waiting

    explicit CapOut(Print &o) : out(o) {}     // gnu++11 (Arduino-ESP32 2.x) needs it

    void line(const char *s, size_t n)
    {
        if (timeouts < 3) {
            int room = out.availableForWrite();
            if (room > 0) paced = true;
            if (paced) {
                const uint32_t t0 = millis();
                for (;;) {
                    if (room > size) size = room;
                    const uint32_t waited = millis() - t0;
                    const int spare = std::min((int)n + size / 2, size);
                    if (waited >= CAP_ROOM_MS || (room >= (int)n && (room >= spare || waited >= CAP_SPARE_MS))) break;
                    delay(1);
                    room = out.availableForWrite();
                }
                timeouts = room < (int)n ? timeouts + 1 : 0;
            }
        }
        out.write((const uint8_t *)s, n);     // one call: other tasks' prints land between lines
    }
};

// Prints one row as "GFXCAP P <row> <pixel> <base64>" lines and adds its pixels to crc.
static void capRow(CapOut &to, int32_t row, const uint16_t *px, int16_t w, uint32_t &crc)
{
    static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char line[CAP_LINE];
    for (int16_t x = 0; x < w; x += CAP_PIECE) {
        const uint16_t *p = px + x;
        const int16_t count = (int16_t)std::min<int32_t>(CAP_PIECE, w - x);
        size_t n = (size_t)snprintf(line, sizeof line, "GFXCAP P %ld %d ", (long)row, (int)x);

        // Base64 of the pixels' bytes, 3 bytes -> 4 characters.
        const uint32_t bytes = (uint32_t)count * 2;
        auto byteAt = [&](uint32_t i) -> uint8_t { uint16_t v = p[i >> 1]; return (i & 1) ? (uint8_t)(v >> 8) : (uint8_t)(v & 0xFF); };
        for (uint32_t i = 0; i < bytes; i += 3) {
            uint32_t b0 = byteAt(i);
            uint32_t b1 = (i + 1 < bytes) ? byteAt(i + 1) : 0;
            uint32_t b2 = (i + 2 < bytes) ? byteAt(i + 2) : 0;
            uint32_t v  = (b0 << 16) | (b1 << 8) | b2;
            line[n++] = B64[(v >> 18) & 63];
            line[n++] = B64[(v >> 12) & 63];
            line[n++] = (i + 1 < bytes) ? B64[(v >> 6) & 63] : '=';
            line[n++] = (i + 2 < bytes) ? B64[v & 63] : '=';
        }
        line[n++] = '\n';
        to.line(line, n);
    }
    for (int16_t i = 0; i < w; i++) { crcAdd(crc, px[i] & 0xFF); crcAdd(crc, px[i] >> 8); }
}

// Shared by captureScreen() and captureCanvas().  fetch(y, rows, buf) fills rows x w pixels.
// check(crc) returns "OK" or "CHANGED" once every row is printed.
static bool capWrite(Print &out, const char *label, int16_t x, int16_t y, int16_t w, int16_t h,
                     std::function<bool(int16_t y, int16_t rows, uint16_t *buf)> fetch,
                     std::function<const char *(uint32_t crc)> check)
{
    char name[33];
    capLabel(name, sizeof name, label);
    CapOut to(out);
    char text[CAP_LINE];
    to.line(text, (size_t)snprintf(text, sizeof text, "GFXCAP BEGIN 2 %s %d %d %d %d\n", name, (int)x, (int)y, (int)w, (int)h));

    int16_t band = (int16_t)std::max<int32_t>(1, std::min<int32_t>(h, (int32_t)(CAP_BAND_BYTES / 2 / (uint32_t)w)));
    uint16_t *buf = (uint16_t *)malloc((size_t)w * band * 2);
    uint32_t crc  = 0xFFFFFFFFu;
    bool     ok   = buf != nullptr;
    for (int16_t r = 0; ok && r < h; r += band) {
        int16_t rows = (int16_t)std::min<int32_t>(band, h - r);
        if (!fetch(y + r, rows, buf)) { ok = false; break; }
        for (int16_t k = 0; k < rows; k++) capRow(to, r + k, buf + (size_t)k * w, w, crc);
    }
    free(buf);
    crc = ~crc;
    const char *state = ok ? check(crc) : "FAILED";
    to.line(text, (size_t)snprintf(text, sizeof text, "GFXCAP END %08lX %s\n", (unsigned long)crc, state));
    return ok;
}

bool ESP32PhoneDisplay::captureScreen(Print &out, const char *label, int16_t x, int16_t y,
                                      int16_t w, int16_t h, uint32_t timeoutMs)
{
    if (w <= 0) w = (int16_t)(width()  - x);
    if (h <= 0) h = (int16_t)(height() - y);
    if (w <= 0 || h <= 0) {
        Serial.printf("[GFX] captureScreen: empty rectangle at %d,%d (screen %u x %u)\n",
                      (int)x, (int)y, (unsigned)width(), (unsigned)height());
        return false;
    }
    GfxDisplayInfo from;
    if (!_transport.canSend() || !chooseReader("captureScreen", from)) {
        if (!_transport.canSend()) Serial.println("[GFX] captureScreen: no display connected");
        return false;
    }
    _captureSource = from.id;                            // one display for the whole picture
    if (from.id)
    {
        const char *type = gfxDisplayTypeName(from.type);      // "web 192.168.1.28", or just "Bluetooth"
        const bool named = strncmp(from.name, type, strlen(type)) != 0;
        Serial.printf("[GFX] captureScreen: from display %u (%s%s%s)\n", (unsigned)from.id,
                      named ? type : "", named ? " " : "", from.name);
    }
    uint32_t t0 = millis();
    bool ok = capWrite(out, label, x, y, w, h,
        [&](int16_t yy, int16_t rows, uint16_t *buf) { return readPixels(x, yy, w, rows, buf, timeoutMs); },
        [&](uint32_t crc) -> const char * {
            uint32_t now = 0;
            if (!readChecksum(x, y, w, h, &now, timeoutMs)) return "OK";   // could not check: keep what arrived
            return now == crc ? "OK" : "CHANGED";
        });
    _captureSource = 0;
    Serial.printf("[GFX] captureScreen: %d x %d %s in %lu ms\n", (int)w, (int)h, ok ? "done" : "FAILED",
                  (unsigned long)(millis() - t0));
    return ok;
}

void ESP32PhoneDisplay::captureCanvas(Print &out, GFXcanvas16 &canvas, const char *label,
                                      int16_t x, int16_t y, int16_t w, int16_t h)
{
    if (w <= 0) w = (int16_t)(canvas.width()  - x);
    if (h <= 0) h = (int16_t)(canvas.height() - y);
    if (w <= 0 || h <= 0) return;
    capWrite(out, label, x, y, w, h,
        [&](int16_t yy, int16_t rows, uint16_t *buf) {
            for (int32_t j = 0; j < rows; j++)
                for (int32_t i = 0; i < w; i++) {
                    int32_t px = x + i, py = yy + j;
                    buf[j * w + i] = (px >= 0 && py >= 0 && px < canvas.width() && py < canvas.height())
                                   ? canvas.getPixel((int16_t)px, (int16_t)py) : 0;
                }
            return true;
        },
        [](uint32_t) -> const char * { return "OK"; });
}

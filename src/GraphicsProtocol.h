#pragma once
#include <stdint.h>

// -----------------------------------------------------------------------------
//  GraphicsProtocol.h — GFX command opcodes and packed payload structs
//
//  This file is shared between the ESP32 library and the iPhone app renderer.
//  It defines the binary layout of every GFX command on the wire.
//
//  PACKING IS CRITICAL — structs are transmitted byte-for-byte over BLE/WiFi.
//  Do not add fields, change types, or reorder without updating both sides.
// -----------------------------------------------------------------------------

#define GFX_PROTOCOL_VERSION 2

// Largest frame the library will send, header included (magic + len + cmd + payload).
// This is below the 16-bit length field on purpose: transports buffer whole frames
// (WiFiTransport holds 4 KB) and a frame that can never fit would stall the link.
// Bitmaps are cut into ~2 KB strips; ESP32PhoneDisplay drops any other command that
// exceeds this and prints a warning.  Receivers must accept at least this much.
#ifndef GFX_MAX_FRAME_BYTES
#define GFX_MAX_FRAME_BYTES 4096
#endif

// ── Command opcodes ───────────────────────────────────────────────────────────
enum GfxCommand : uint8_t
{
    // System
    GFX_CMD_BEGIN           = 0x01,
    GFX_CMD_FILL_SCREEN     = 0x02,
    GFX_CMD_FLUSH           = 0x03,
    GFX_CMD_SET_ROTATION    = 0x05,
    GFX_CMD_INVERT_DISPLAY  = 0x06,

    // ── Display session ───────────────────────────────────────────────────────
    GFX_CMD_CLOSE_DISPLAY   = 0x07,  // no payload — end session, clear screen
    GFX_CMD_SET_TITLE       = 0x08,  // payload: UTF-8 string (no null terminator)
    GFX_CMD_CLEAR_BUTTONS   = 0x09,  // no payload — remove all toolbar buttons
    GFX_CMD_ADD_BUTTON      = 0x0A,  // payload: keyCode(u8) labelLen(u8) label(utf8)
                                      //   keyCode: BC_CMD_KEY1(0xF2) or BC_CMD_KEY2(0xF3)
                                      //   KEY1 always renders left of KEY2
    GFX_CMD_VERSION_QUERY   = 0x0B,  // no payload — "what link protocol and features do you support?"
                                      //   Sent by the library when a display becomes available.  The
                                      //   display answers BC_CMD_VERSION (Protocol.h).  Displays that
                                      //   do not know it ignore it (they are protocol 1.0).
    GFX_CMD_READ_CHECKSUM   = 0x0C,  // GfxReadRectPayload — "send me a CRC-32 of these pixels".
                                      //   The display answers BC_CMD_PIXEL_CHECKSUM (Protocol.h).
    GFX_CMD_READ_PIXELS     = 0x0D,  // GfxReadRectPayload — "send me these pixels".  The display
                                      //   answers with BC_CMD_PIXEL_DATA frames.  Both are answered
                                      //   after every command before them has been drawn.
    // Reserved: GFX_CMD_FLUSH_SYNC = 0x04  — future sprint


    // Pixels & Lines
    GFX_CMD_DRAW_PIXEL      = 0x10,
    GFX_CMD_DRAW_LINE       = 0x11,
    GFX_CMD_DRAW_FAST_HLINE = 0x12,
    GFX_CMD_DRAW_FAST_VLINE = 0x13,

    // Rectangles
    GFX_CMD_DRAW_RECT       = 0x20,
    GFX_CMD_FILL_RECT       = 0x21,
    GFX_CMD_DRAW_ROUNDRECT  = 0x22,
    GFX_CMD_FILL_ROUNDRECT  = 0x23,

    // Circles & Triangles
    GFX_CMD_DRAW_CIRCLE     = 0x30,
    GFX_CMD_FILL_CIRCLE     = 0x31,
    GFX_CMD_DRAW_TRIANGLE   = 0x32,
    GFX_CMD_FILL_TRIANGLE   = 0x33,

    // Bitmaps
    GFX_CMD_DRAW_BITMAP     = 0x40,
    GFX_CMD_DRAW_BITMAP_BG  = 0x41,
    GFX_CMD_DRAW_BITMAP_FG  = 0x42,  // 1-bit, explicit foreground colour (0x40 carries none)
    GFX_CMD_DRAW_RGB_BITMAP = 0x43,  // RGB565 pixels
    GFX_CMD_DRAW_RGB_BITMAP_MASK = 0x44,  // 1-bit mask + RGB565 pixels
    GFX_CMD_DRAW_GRAY_BITMAP = 0x45, // 8-bit gray pixels, shown as a gray ramp

    // Text
    GFX_CMD_SET_CURSOR        = 0x50,
    GFX_CMD_SET_TEXT_COLOR    = 0x51,
    GFX_CMD_SET_TEXT_COLOR_BG = 0x52,
    GFX_CMD_SET_TEXT_SIZE     = 0x53,
    GFX_CMD_SET_TEXT_WRAP     = 0x54,
    GFX_CMD_CP437             = 0x55,
    GFX_CMD_SET_FONT          = 0x56,  // fontId(2): 0 = built-in font, 1..GFX_FONT_SLOTS = a sent font
    GFX_CMD_WRITE_CHAR        = 0x57,
    GFX_CMD_FONT_DEFINE       = 0x5A,  // start sending a GFXfont into a slot (GfxFontDefinePayload)
    GFX_CMD_FONT_CHUNK        = 0x5B,  // part of that font's data (GfxFontChunkPayload + bytes)
    GFX_CMD_FONT_QUERY        = 0x5C,  // "do you keep these fonts?" (GfxFontQueryPayload + items);
                                       //   the display answers BC_CMD_FONT_HAVE (Protocol.h)

    // Optional / future
    GFX_CMD_GET_TEXT_BOUNDS   = 0x60,

    // Touch control (ESP32 → iPhone)
    // Tell the iPhone to start/stop/configure sending touch events.
    // See RemoteTouchScreen.h for the full touch API.
    GFX_CMD_TOUCH_BEGIN       = 0x70,  // start touch reporting
    GFX_CMD_TOUCH_END         = 0x71,  // stop touch reporting
    GFX_CMD_TOUCH_DELAY       = 0x72,  // update move throttle interval

    // Transport (0xF0-0xFF — see Protocol.h)
    GFX_CMD_PING              = 0xF0,
};

// ── Struct packing ────────────────────────────────────────────────────────────
#if defined(__GNUC__)
#  define GFX_PACKED __attribute__((packed))
#else
#  pragma pack(push, 1)
#  define GFX_PACKED
#endif

// ── Packet header (precedes every command on the wire) ────────────────────────
struct GFX_PACKED GfxPacketHeader
{
    uint8_t  magic;   // 0xA5
    uint16_t length;  // little-endian: bytes after this 3-byte header
};

// ── Payload structs ───────────────────────────────────────────────────────────

struct GFX_PACKED GfxBeginPayload        { uint16_t width; uint16_t height; };
struct GFX_PACKED GfxClearPayload        { uint16_t color; };
struct GFX_PACKED GfxSetRotationPayload  { uint8_t  rotation; };
struct GFX_PACKED GfxInvertDisplayPayload{ uint8_t  invert; };

struct GFX_PACKED GfxDrawPixelPayload    { int16_t x; int16_t y; uint16_t color; };
struct GFX_PACKED GfxDrawLinePayload     { int16_t x0; int16_t y0; int16_t x1; int16_t y1; uint16_t color; };
struct GFX_PACKED GfxFastLinePayload     { int16_t x; int16_t y; int16_t length; uint16_t color; };

struct GFX_PACKED GfxRectPayload         { int16_t x; int16_t y; int16_t w; int16_t h; uint16_t color; };
struct GFX_PACKED GfxRoundRectPayload    { int16_t x; int16_t y; int16_t w; int16_t h; int16_t r; uint16_t color; };
struct GFX_PACKED GfxCirclePayload       { int16_t x; int16_t y; int16_t r; uint16_t color; };
struct GFX_PACKED GfxTrianglePayload     { int16_t x0; int16_t y0; int16_t x1; int16_t y1; int16_t x2; int16_t y2; uint16_t color; };

// Bitmap payloads — bitmap bytes follow immediately after struct
struct GFX_PACKED GfxBitmapPayload       { int16_t x; int16_t y; int16_t w; int16_t h; };
struct GFX_PACKED GfxBitmapBgPayload     { int16_t x; int16_t y; int16_t w; int16_t h; uint16_t fg; uint16_t bg; };
struct GFX_PACKED GfxBitmapFgPayload     { int16_t x; int16_t y; int16_t w; int16_t h; uint16_t fg; };
// 0x43 / 0x44 / 0x45: header is x,y,w,h. Then, per opcode:
//   0x43  w*h RGB565 pixels (u16 little-endian, row-major)
//   0x44  1-bit mask ((w+7)/8*h bytes, rows padded, MSB first, 1 = draw) then w*h RGB565 pixels
//   0x45  w*h 8-bit gray pixels
// A frame whose payload is shorter than this, or with w<1 or h<1, must be ignored by the display.
struct GFX_PACKED GfxImagePayload        { int16_t x; int16_t y; int16_t w; int16_t h; };

struct GFX_PACKED GfxSetCursorPayload      { int16_t x; int16_t y; };
struct GFX_PACKED GfxSetTextColorPayload   { uint16_t color; };
struct GFX_PACKED GfxSetTextColorBgPayload { uint16_t fg; uint16_t bg; };
struct GFX_PACKED GfxSetTextSizePayload    { uint8_t size; };
struct GFX_PACKED GfxSetTextWrapPayload    { uint8_t wrap; };
struct GFX_PACKED GfxCp437Payload          { uint8_t enable; };
// Longest ADD_BUTTON label the library sends (bytes of UTF-8).
#define GFX_MAX_BUTTON_CHARS  8

struct GFX_PACKED GfxSetFontPayload        { uint16_t fontId; };

// ── Fonts sent by the ESP (0x5A / 0x5B; 0x58 is the app's writeTextUTF8) ─────────────────────────────────────────
// setFont(font) sends the font to the displays the first time it is used on a connection, then
// selects it with SET_FONT.  Font data is the glyph table, glyphCount records of 7 packed bytes
// (bitmapOffset u16 LE, width, height, xAdvance, xOffset i8, yOffset i8), followed by bitmapBytes
// of glyph bitmaps, exactly as in the GFXfont.  FONT_CHUNK carries it in pieces of at most
// GFX_FONT_CHUNK_BYTES; offset counts from the start of the glyph table.  A display uses the font
// only once every byte has arrived (and the fingerprint matches); until then it uses the built-in font.
// The fingerprint covers the whole font (header, glyph table and bitmaps), so it can name a font in
// a display's cache: two fonts with the same fingerprint are the same font.
// SET_FONT fontId: 0 = built-in font, 1..GFX_FONT_SLOTS = slot.  Bit 15 set = "restore": select the
// font WITHOUT Adafruit_GFX's 6-pixel baseline move (the library re-selects the font this way after
// a display reconnects, when the display has not seen the original setFont()).
#define GFX_FONT_SLOTS        8
#define GFX_FONT_CHUNK_BYTES  1024
#define GFX_FONT_ID_RESTORE   0x8000
struct GFX_PACKED GfxFontDefinePayload {
    uint8_t  slot;         // 1..GFX_FONT_SLOTS
    uint32_t fingerprint;  // CRC-32 of first, last, yAdvance, the packed glyph table and the bitmaps
    uint16_t first;        // GFXfont.first
    uint16_t last;         // GFXfont.last
    uint8_t  yAdvance;     // GFXfont.yAdvance
    uint16_t glyphCount;   // last - first + 1
    uint32_t bitmapBytes;  // length of the glyph bitmaps
};
struct GFX_PACKED GfxFontChunkPayload    { uint8_t slot; uint32_t offset; /* bytes follow */ };
// ── Pixel readback (0x0C / 0x0D) ──────────────────────────────────────────────
// The display answers from its picture at the size given to begin() (not the phone's screen
// pixels), in the current rotation, so pixel (x, y) is the sketch's pixel (x, y).  The
// rectangle may run off the screen: pixels outside it read as 0.  Pixels are RGB565, row-major
// over the rectangle.  The checksum is CRC-32 (zlib) of them as little-endian bytes, the same
// as ESP32PhoneDisplay::pixelChecksum().  id is echoed in the answer.
struct GFX_PACKED GfxReadRectPayload       { uint8_t id; int16_t x; int16_t y; int16_t w; int16_t h; };

// FONT_QUERY (displays with GFX_CAP_FONT_CACHE keep every font they receive, by fingerprint, across
// connections and app launches).  For each item the display looks the fingerprint up: if it keeps
// that font, it puts it in the slot now, as if FONT_DEFINE had sent it; if not, it empties the slot.
// It does this in order with the drawing commands, but answers BC_CMD_FONT_HAVE at once, with bit k
// set when it keeps item k.  The library then sends only the fonts some display lacks.
struct GFX_PACKED GfxFontQueryPayload    { uint8_t id; uint8_t count; /* count x GfxFontQueryItem follow */ };
struct GFX_PACKED GfxFontQueryItem       { uint8_t slot; uint32_t fingerprint; };
struct GFX_PACKED GfxWriteCharPayload      { uint8_t c; };
struct GFX_PACKED GfxGetTextBoundsPayload  { int16_t x; int16_t y; /* text bytes follow */ };

// ── Touch control payloads ────────────────────────────────────────────────────

// TOUCH_BEGIN payload.
// mode:
//   0x00 = single touch — emulates Adafruit_TouchScreen (resistive) and
//          Adafruit_FT6206 / Adafruit_CST816 (capacitive single-touch).
//          Sketch code using getPoint() + p.z > MINPRESSURE works unchanged.
//   0x01 = single touch + gestures (swipe, double-tap, long-press) -- future
//   0x02 = multi-touch, up to 5 points, different API -- future
// move_interval_ms: throttle between TOUCH_MOVE events (uint16 LE).
//   0 = every event, 50 = 50ms (20Hz default), 100 = 10Hz.
struct GFX_PACKED GfxTouchBeginPayload {
    uint8_t  mode;               // touch mode (see above)
    uint16_t move_interval_ms;   // TOUCH_MOVE throttle in ms (little-endian)
};

// TOUCH_END — no payload, send as zero-byte payload frame

// TOUCH_DELAY payload — update move throttle while touch is active
struct GFX_PACKED GfxTouchDelayPayload {
    uint16_t move_interval_ms;   // new throttle in ms (little-endian)
};

#if !defined(__GNUC__)
#  pragma pack(pop)
#endif
#pragma once
#include <Arduino.h>

// -----------------------------------------------------------------------------
//  Protocol.h — back-channel (iPhone -> ESP32) framing and command constants
//
//  The GFX command opcodes and payload structs live in GraphicsProtocol.h.
//  This file covers only the back-channel: touch, keys, and pong.
//
//  Frame format (all back-channel frames):
//    [BC_MAGIC]  1 byte   0xA5
//    [lenLo]     1 byte   little-endian uint16: bytes after 3-byte header
//    [lenHi]     1 byte
//    [cmd]       1 byte   BC_CMD_* constant
//    [payload]   0+ bytes command-specific
// -----------------------------------------------------------------------------

static constexpr uint8_t BC_MAGIC = 0xA5;

// ── Transport ─────────────────────────────────────────────────────────────────
static constexpr uint8_t BC_CMD_PING = 0xF0;  // reserved
static constexpr uint8_t BC_CMD_PONG = 0xF1;  // reply to GFX_CMD_PING, no payload

// ── Key commands (GFX test buttons) ──────────────────────────────────────────
static constexpr uint8_t BC_CMD_KEY1 = 0xF2;  // no payload
static constexpr uint8_t BC_CMD_KEY2 = 0xF3;  // no payload

// ── App events (iPhone → ESP32) ──────────────────────────────────────────────

// Sent when app returns to foreground after being backgrounded — display state
// is unknown, ESP32 should rebuild current display. Not sent on fresh connect
// or reconnect; use BC_CMD_DISPLAY_AVAILABLE for those cases.
static constexpr uint8_t BC_CMD_REDRAW_REQUEST = 0xE0;  // no payload

// Sent ~100ms after connect/reconnect (0x01) and when display goes offline
// (0x00 — app backgrounded, phone locked, app switch, clean disconnect).
// Payload: 1 byte — 0x01 = available, 0x00 = unavailable.
// Primary signal for pausing/resuming drawing and triggering initial redraw.
static constexpr uint8_t BC_CMD_DISPLAY_AVAILABLE = 0xE1;  // payload: 1 byte

// Reserved for future use — response to GFX_CMD_FLUSH_SYNC (future sprint).
static constexpr uint8_t BC_CMD_FLUSH_DONE = 0xE2;

// Reply to GFX_CMD_VERSION_QUERY (sent by the library when a display becomes
// available).  Payload 8 bytes: major(u8) minor(u8) reserved(u16, 0) caps(u32 LE).
// A display that never answers is a link protocol 1.0 device with unknown caps.
static constexpr uint8_t BC_CMD_VERSION = 0xE3;
static constexpr uint8_t BC_VERSION_PAYLOAD_LEN = 8;

// Answers to GFX_CMD_READ_CHECKSUM / GFX_CMD_READ_PIXELS (GraphicsProtocol.h).
//   PIXEL_CHECKSUM  id(u8) status(u8) crc(u32 LE)
//   PIXEL_DATA      id(u8) status(u8) offset(u32 LE) then up to GFX_READBACK_CHUNK_PIXELS
//                   RGB565 pixels (u16 LE).  offset = index of the first pixel in the rectangle.
//                   The frames come in order; the last one ends at w*h.  On error: one frame,
//                   no pixels.
static constexpr uint8_t BC_CMD_PIXEL_CHECKSUM = 0xE4;
static constexpr uint8_t BC_CMD_PIXEL_DATA     = 0xE5;
static constexpr uint8_t BC_PIXEL_OK          = 0;   // status values
static constexpr uint8_t BC_PIXEL_NO_SURFACE  = 1;   // display has no picture yet (no begin())
static constexpr uint8_t BC_PIXEL_BAD_RECT    = 2;   // empty or too big a rectangle
static constexpr uint16_t GFX_READBACK_CHUNK_PIXELS = 240;   // most pixels in one PIXEL_DATA frame

// Reply to GFX_CMD_FONT_QUERY (GraphicsProtocol.h).  Payload 2 bytes: id(u8, echoed) have(u8):
// bit k set = the display keeps the font of item k and has put it in that item's slot.
static constexpr uint8_t BC_CMD_FONT_HAVE = 0xE6;
static constexpr uint8_t BC_FONT_HAVE_PAYLOAD_LEN = 2;

// ── Link protocol level and capability bits ──────────────────────────────────
//  Level is major<<8 | minor.  1.0 = the protocol as shipped; 1.1 will add the
//  acked stream and resume.  Capability bits say what a display can do.  Unused
//  bits are zero; receivers ignore bits they do not know.
static constexpr uint16_t GFX_PROTOCOL_1_0 = 0x0100;
static constexpr uint16_t GFX_PROTOCOL_1_1 = 0x0101;

static constexpr uint32_t GFX_CAP_BITMAP_1BIT = 1u << 0;   // 0x40..0x42
static constexpr uint32_t GFX_CAP_BITMAP_RGB  = 1u << 1;   // 0x43..0x45
static constexpr uint32_t GFX_CAP_TOUCH       = 1u << 2;
static constexpr uint32_t GFX_CAP_KEYS        = 1u << 3;   // toolbar buttons / keys
static constexpr uint32_t GFX_CAP_TITLE       = 1u << 4;
static constexpr uint32_t GFX_CAP_FONTS       = 1u << 5;   // GFXfonts sent by the ESP (0x56, 0x5A, 0x5B)
static constexpr uint32_t GFX_CAP_UTF8        = 1u << 6;   // UTF-8 text (issue #6)
static constexpr uint32_t GFX_CAP_ACKED_STREAM = 1u << 7;  // link protocol 1.1
static constexpr uint32_t GFX_CAP_READBACK    = 1u << 8;   // answers READ_CHECKSUM / READ_PIXELS (0x0C, 0x0D)
static constexpr uint32_t GFX_CAP_FONT_CACHE  = 1u << 9;   // keeps sent fonts, answers FONT_QUERY (0x5C)
// What the shipped apps do today:
static constexpr uint32_t GFX_CAPS_BASELINE = 0x1F;
// "Unknown: do not restrict anything" (no display has answered).
static constexpr uint32_t GFX_CAPS_UNKNOWN  = 0xFFFFFFFFu;

// ── Touch events ─────────────────────────────────────────────────────────────
//  Coordinates are mapped to virtual display space (0,0)..(w-1,h-1).
//  Compatible with Adafruit_TouchScreen TSPoint API — see RemoteTouchScreen.h.
//
//  DOWN/MOVE payload: x(2LE) y(2LE) z(1)   — z=0xFF on contact
//  UP    payload:     none
static constexpr uint8_t BC_CMD_TOUCH_DOWN = 0x10;
static constexpr uint8_t BC_CMD_TOUCH_MOVE = 0x11;
static constexpr uint8_t BC_CMD_TOUCH_UP   = 0x12;

static constexpr uint8_t BC_TOUCH_PAYLOAD_LEN = 5;    // x(2)+y(2)+z(1)
static constexpr uint8_t BC_NO_PAYLOAD_LEN    = 0;

// Touch mode values — used in GfxTouchBeginPayload.mode
static constexpr uint8_t TOUCH_MODE_RESISTIVE      = 0x00; // Adafruit_TouchScreen emulation
static constexpr uint8_t TOUCH_MODE_CAP_SINGLE     = 0x01; // capacitive single (future)
static constexpr uint8_t TOUCH_MODE_CAP_MULTI      = 0x02; // capacitive multi  (future)

// z value reported by iPhone for touch contact.
// iPhone capacitive screens have no real pressure — we use a fixed mid-scale
// value (128) so it is always above any MINPRESSURE threshold used in
// Adafruit_TouchScreen sketches (typically 10-100).
static constexpr uint8_t BC_TOUCH_Z_CONTACT = 128;
static constexpr uint8_t BC_TOUCH_Z_NONE    = 0;

// Default move throttle — 50ms (20Hz). Good balance for UI interaction vs
// BLE/WiFi bandwidth. Adjust with RemoteTouchScreen::setDelay() or
// GFX_CMD_TOUCH_DELAY if your sketch needs faster or slower updates.
static constexpr uint16_t TOUCH_MOVE_INTERVAL_MS_DEFAULT = 50;
// GfxHistory.h -- what a display that joins late has to be told before it replays the frames
// since the last clear screen.
//
// Feed it every frame sent, in order.  When startsPicture() is true for a frame, save() the
// state first: that copy, with the frames from there on, rebuilds the picture.
//
// Not thread safe: the transport that owns it holds its own lock around every call.
#pragma once

#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>
#include "GfxMemory.h"
#include "GraphicsProtocol.h"

class GfxHistory {
public:
    // A whole frame: magic, length, command, payload.
    static uint8_t command(const uint8_t *frame, size_t len) { return len >= 4 ? frame[3] : 0; }

    // A frame after which nothing drawn before it can be seen.
    static bool startsPicture(uint8_t cmd) { return cmd == GFX_CMD_BEGIN || cmd == GFX_CMD_FILL_SCREEN; }

    // Frames that ask a question or keep the link alive: not for a display that joins later.
    static bool replayable(uint8_t cmd) {
        return cmd != GFX_CMD_PING && cmd != GFX_CMD_VERSION_QUERY &&
               cmd != GFX_CMD_READ_CHECKSUM && cmd != GFX_CMD_READ_PIXELS;
    }

    // Settings as they stand now.  Keep the copy that goes with the start of the picture.
    void save() { _saved = _now; _fontsChanged = false; }

    // False when a font slot was reused after save(): the frames between then and now name a
    // font that is no longer kept here.
    bool intact() const { return !_fontsChanged; }

    // False when a font slot is known by fingerprint only: a display without that font cached
    // cannot be given it from here.
    // No less than what prelude() will add.
    size_t preludeBound() const {
        size_t n = 1024;                               // settings, title and buttons
        for (const Font &f : _fonts)
            if (f.used) n += f.define.size() + f.body.size() + 16 * (f.body.size() / GFX_FONT_CHUNK_BYTES + 2);
        return n;
    }
    bool fontsComplete() const {
        for (const Font &f : _fonts) if (f.used && !f.complete()) return false;
        return true;
    }

    void reset() { _now = State(); _saved = State(); for (Font &f : _fonts) f = Font(); _fontsChanged = false; }

    void observe(const uint8_t *frame, size_t len) {
        if (len < 4) return;
        const uint8_t *p = frame + 4;
        const size_t n = len - 4;
        State &s = _now;
        switch (frame[3]) {
        case GFX_CMD_BEGIN:
            if (n >= 4) {                              // full reset; the font and touch stay
                State fresh;
                fresh.begun = true; fresh.w = u16(p); fresh.h = u16(p + 2);
                fresh.font = s.font;
                fresh.touch = s.touch; fresh.touchMode = s.touchMode; fresh.touchMs = s.touchMs;
                s = fresh;
            }
            break;
        case GFX_CMD_CLOSE_DISPLAY:  s.title.clear(); s.buttons.clear(); break;
        case GFX_CMD_SET_ROTATION:   if (n >= 1) s.rotation = p[0] & 3; break;
        case GFX_CMD_INVERT_DISPLAY: if (n >= 1) s.invert = p[0]; break;
        case GFX_CMD_SET_TITLE:      s.title.assign(reinterpret_cast<const char *>(p), n); break;
        case GFX_CMD_CLEAR_BUTTONS:  s.buttons.clear(); break;
        case GFX_CMD_ADD_BUTTON:
            if (n >= 2) {
                for (size_t i = 0; i < s.buttons.size(); i++)
                    if (s.buttons[i][0] == p[0]) { s.buttons.erase(s.buttons.begin() + i); break; }
                s.buttons.emplace_back(p, p + n);
            }
            break;
        case GFX_CMD_TOUCH_BEGIN:    if (n >= 3) { s.touch = true; s.touchMode = p[0]; s.touchMs = u16(p + 1); } break;
        case GFX_CMD_TOUCH_END:      s.touch = false; break;
        case GFX_CMD_TOUCH_DELAY:    if (n >= 2) s.touchMs = u16(p); break;
        case GFX_CMD_SET_CURSOR:     if (n >= 4) { s.cx = (int16_t)u16(p); s.cy = (int16_t)u16(p + 2); } break;
        case GFX_CMD_SET_TEXT_COLOR:    if (n >= 2) s.fg = s.bg = u16(p); break;
        case GFX_CMD_SET_TEXT_COLOR_BG: if (n >= 4) { s.fg = u16(p); s.bg = u16(p + 2); } break;
        case GFX_CMD_SET_TEXT_SIZE:  if (n >= 1) s.size = p[0] ? p[0] : 1; break;
        case GFX_CMD_SET_TEXT_WRAP:  if (n >= 1) s.wrap = p[0]; break;
        case GFX_CMD_CP437:          if (n >= 1) s.cp437 = p[0]; break;
        case GFX_CMD_SET_FONT:
            if (n >= 2) {
                uint16_t id = u16(p) & ~GFX_FONT_ID_RESTORE;
                if (id > GFX_FONT_SLOTS) break;
                if (!(u16(p) & GFX_FONT_ID_RESTORE)) {             // Adafruit_GFX baseline rule
                    if (id && !s.font) s.cy += 6;
                    else if (!id && s.font) s.cy -= 6;
                }
                s.font = (uint8_t)id;
            }
            break;
        case GFX_CMD_WRITE_CHAR:     if (n >= 1) advance(p[0]); break;
        case GFX_CMD_FONT_DEFINE:    fontDefine(p, n); break;
        case GFX_CMD_FONT_CHUNK:     fontChunk(p, n); break;
        case GFX_CMD_FONT_QUERY:
            if (n >= 2 && n >= 2u + 5u * p[1])
                for (int k = 0; k < p[1]; k++) fontQueried(p[2 + 5 * k], u32(p + 3 + 5 * k));
            break;
        default: break;
        }
    }

    // Append the frames that put a new display into the saved state.
    void prelude(std::vector<uint8_t> &out) const {
        const State &s = _saved;
        if (s.begun) { uint8_t p[4]; put16(p, s.w); put16(p + 2, s.h); frame(out, GFX_CMD_BEGIN, p, 4); }
        byteFrame(out, GFX_CMD_SET_ROTATION, s.rotation);
        byteFrame(out, GFX_CMD_INVERT_DISPLAY, s.invert);
        if (!s.title.empty()) frame(out, GFX_CMD_SET_TITLE, reinterpret_cast<const uint8_t *>(s.title.data()), s.title.size());
        for (const auto &b : s.buttons) frame(out, GFX_CMD_ADD_BUTTON, b.data(), b.size());
        if (s.touch) { uint8_t p[3] = {s.touchMode}; put16(p + 1, s.touchMs); frame(out, GFX_CMD_TOUCH_BEGIN, p, 3); }
        for (int slot = 1; slot <= GFX_FONT_SLOTS; slot++) fontFrames(out, slot);
        { uint8_t p[2]; put16(p, (uint16_t)(s.font | GFX_FONT_ID_RESTORE)); if (s.font) frame(out, GFX_CMD_SET_FONT, p, 2); }
        { uint8_t p[4]; put16(p, s.fg); put16(p + 2, s.bg); frame(out, GFX_CMD_SET_TEXT_COLOR_BG, p, 4); }
        byteFrame(out, GFX_CMD_SET_TEXT_SIZE, s.size);
        byteFrame(out, GFX_CMD_SET_TEXT_WRAP, s.wrap);
        byteFrame(out, GFX_CMD_CP437, s.cp437);
        { uint8_t p[4]; put16(p, (uint16_t)s.cx); put16(p + 2, (uint16_t)s.cy); frame(out, GFX_CMD_SET_CURSOR, p, 4); }
    }

private:
    struct State {
        bool     begun = false;
        uint16_t w = 0, h = 0;
        uint8_t  rotation = 0, invert = 0;
        std::string title;
        std::vector<std::vector<uint8_t>> buttons;     // ADD_BUTTON payloads
        bool     touch = false;
        uint8_t  touchMode = 0;
        uint16_t touchMs = 0;
        uint16_t fg = 0xFFFF, bg = 0xFFFF;
        uint8_t  size = 1, wrap = 1, cp437 = 0, font = 0;
        int16_t  cx = 0, cy = 0;
    };
    // A font in a slot: sent whole (header + body), or only asked for by fingerprint.
    struct Font {
        bool     used = false;
        uint32_t fp = 0;
        std::vector<uint8_t> define;                   // FONT_DEFINE payload, empty if only queried
        std::vector<uint8_t> body;                     // glyph table and bitmaps
        size_t   got = 0;
        bool complete() const { return !define.empty() && got == body.size(); }
    };

    static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
    static uint32_t u32(const uint8_t *p) { return u16(p) | ((uint32_t)u16(p + 2) << 16); }
    static void put16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
    static void frame(std::vector<uint8_t> &out, uint8_t cmd, const uint8_t *p, size_t n) {
        const uint8_t head[4] = {0xA5, (uint8_t)((n + 1) & 0xFF), (uint8_t)((n + 1) >> 8), cmd};
        out.insert(out.end(), head, head + 4);
        out.insert(out.end(), p, p + n);
    }
    static void byteFrame(std::vector<uint8_t> &out, uint8_t cmd, uint8_t v) { frame(out, cmd, &v, 1); }

    Font *slotFor(uint8_t slot, uint32_t fp) {
        if (slot < 1 || slot > GFX_FONT_SLOTS) return nullptr;
        Font &f = _fonts[slot - 1];
        if (f.used && f.fp != fp) { _fontsChanged = true; f = Font(); }
        f.used = true;
        f.fp = fp;
        return &f;
    }
    void fontDefine(const uint8_t *p, size_t n) {
        if (n < 16) return;
        const uint16_t count = u16(p + 10);
        const uint32_t bytes = 7u * count + u32(p + 12);
        Font *f = slotFor(p[0], u32(p + 1));
        if (!f || bytes > 65536) return;
        std::vector<uint8_t>().swap(f->body);
        f->define.clear();
        f->got = 0;
        if (!gfxRoomFor(bytes)) return;                // not kept: a newcomer is asked for its own copy
        f->define.assign(p, p + n);
        f->body.assign(bytes, 0);
    }
    void fontChunk(const uint8_t *p, size_t n) {
        if (n < 5 || p[0] < 1 || p[0] > GFX_FONT_SLOTS) return;
        Font &f = _fonts[p[0] - 1];
        const uint32_t at = u32(p + 1);
        const size_t len = n - 5;
        if (f.define.empty() || at != f.got || at + len > f.body.size()) return;
        memcpy(f.body.data() + at, p + 5, len);
        f.got += len;
    }
    void fontQueried(uint8_t slot, uint32_t fp) { slotFor(slot, fp); }

    void fontFrames(std::vector<uint8_t> &out, int slot) const {
        const Font &f = _fonts[slot - 1];
        if (!f.used) return;
        if (!f.complete()) {                           // ask the display to use the copy it keeps
            uint8_t p[7] = {0, 1, (uint8_t)slot};
            put16(p + 3, f.fp & 0xFFFF); put16(p + 5, f.fp >> 16);
            frame(out, GFX_CMD_FONT_QUERY, p, sizeof(p));
            return;
        }
        frame(out, GFX_CMD_FONT_DEFINE, f.define.data(), f.define.size());
        for (size_t at = 0; at < f.body.size(); at += GFX_FONT_CHUNK_BYTES) {
            size_t len = f.body.size() - at < GFX_FONT_CHUNK_BYTES ? f.body.size() - at : GFX_FONT_CHUNK_BYTES;
            std::vector<uint8_t> p = {(uint8_t)slot, (uint8_t)at, (uint8_t)(at >> 8), (uint8_t)(at >> 16), (uint8_t)(at >> 24)};
            p.insert(p.end(), f.body.begin() + at, f.body.begin() + at + len);
            frame(out, GFX_CMD_FONT_CHUNK, p.data(), p.size());
        }
    }

    // Where Adafruit_GFX::write() leaves the cursor after one character.
    void advance(uint8_t c) {
        State &s = _now;
        const int width = (s.rotation & 1) ? s.h : s.w;
        const Font *f = s.font ? &_fonts[s.font - 1] : nullptr;
        if (f && f->complete()) {
            const uint8_t *d = f->define.data();
            const uint16_t first = u16(d + 5), last = u16(d + 7);
            const uint8_t yAdvance = d[9];
            if (c == '\n') { s.cx = 0; s.cy += s.size * yAdvance; return; }
            if (c == '\r' || c < first || c > last) return;
            const uint8_t *g = f->body.data() + 7 * (c - first);
            const uint8_t w = g[2], h = g[3], xAdvance = g[4];
            const int8_t xOffset = (int8_t)g[5];
            if (w && h && s.wrap && s.cx + s.size * (xOffset + w) > width) { s.cx = 0; s.cy += s.size * yAdvance; }
            s.cx += xAdvance * s.size;
            return;
        }
        if (c == '\n') { s.cx = 0; s.cy += s.size * 8; }
        else if (c != '\r') {
            if (s.wrap && s.cx + s.size * 6 > width) { s.cx = 0; s.cy += s.size * 8; }
            s.cx += s.size * 6;
        }
    }

    State _now, _saved;
    Font  _fonts[GFX_FONT_SLOTS];
    bool  _fontsChanged = false;
};

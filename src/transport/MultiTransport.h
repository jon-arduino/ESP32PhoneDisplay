#pragma once

// -----------------------------------------------------------------------------
//  MultiTransport — drive up to 4 displays at once (BLE phone, WiFi phone,
//  browser, ...) from one sketch.  Replaces DualTransport.
//
//  Every added transport gets every frame, so all displays show the same
//  picture.  The sketch does not know how many displays exist:
//
//      BleTransport  ble;
//      WiFiTransport wifi(SSID, PASS);
//      MultiTransport multi;
//      ESP32PhoneDisplay display(multi);
//      RemoteTouchScreen ts(multi);
//
//      void setup() {
//          multi.add(ble);               // add BEFORE begin()
//          multi.add(wifi);
//          multi.onDisplayAvailable([](bool on){ if (on) repaintFlag = true; });
//          ble.begin();
//          wifi.begin();
//      }
//
//  Use the MultiTransport's callbacks, not the entries': add() installs its own
//  callbacks on each entry and would replace yours.
//
//  Flow control (stage 1 of MultiDisplayPlan.md)
//    Throttle to the slowest display: send() waits while any entry's buffer is
//    full, exactly as it does today with one display.  Small draws fit in the
//    buffers and never wait.  An entry that accepts nothing for the stall limit
//    (default 2 s) is disconnected (disconnectClient()), the sketch carries on
//    with the others, and the dropped display gets a repaint when it returns.
//    A slow display that keeps draining is never dropped.
//    Needs the entry to implement txSpace()/disconnectClient(); an entry that
//    does not (txSpace() == "unknown") is sent to directly and blocks inside
//    its own send() as it always has.
//
//  Events (each entry fires through here)
//    onConnected     every time an entry connects
//    onDisconnected  when the LAST entry disconnects
//    onDisplayAvailable(true)   every time any display becomes available
//                               (the sketch repaints; all displays get it)
//    onDisplayAvailable(false)  when no display is available any more
//    onRedrawRequest  from any display, at most once per redrawMinGapMs()
//    onTouch / onKey  forwarded from every entry.  (Input owner rule — ignore
//                     input from a non-owner — arrives in stage 3.)
//
//  Threading: callbacks run in the entries' receive tasks.  Set a flag there and
//  draw in loop().  send() is for the sketch task only.
// -----------------------------------------------------------------------------

#include "../GraphicsTransport.h"
#include "../GraphicsProtocol.h"
#include <mutex>

class MultiTransport : public GraphicsTransport
{
public:
    static constexpr uint8_t MAX_ENTRIES = 4;

    // Add a transport (before its begin()).  Returns false when full or when
    // the same transport is added twice.
    bool add(GraphicsTransport &t)
    {
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t == &t) return false;
        if (_n >= MAX_ENTRIES) return false;
        uint8_t i = _n++;
        _e[i].t = &t;

        t.onConnected([this, i]()      { entryConnected(i); });
        t.onDisconnected([this, i]()   { entryDisconnected(i); });
        t.onDisplayAvailable([this, i](bool on) { entryAvailable(i, on); });
        t.onRedrawRequest([this]()     { entryRedraw(); });
        t.onKey([this](uint8_t k)      { if (_onKey) _onKey(k); });
        t.onTouch([this](uint8_t c, int16_t x, int16_t y, uint8_t z) {
            if (_onTouch) _onTouch(c, x, y, z);
        });
        return true;
    }

    // ── Settings ──────────────────────────────────────────────────────────────
    // An entry that accepts no bytes for this long is disconnected.
    void     setStallTimeoutMs(uint32_t ms) { _stallMs = ms; }
    uint32_t stallTimeoutMs() const         { return _stallMs; }

    // Redraw requests closer together than this are merged (stops two displays
    // from ping-ponging repaints).
    void     setRedrawMinGapMs(uint32_t ms) { _redrawGapMs = ms; }
    uint32_t redrawMinGapMs() const         { return _redrawGapMs; }

    // ── Status ────────────────────────────────────────────────────────────────
    uint8_t count()          const { return _n; }
    uint8_t connectedCount() const
    {
        uint8_t c = 0;
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t->canSend()) c++;
        return c;
    }
    uint8_t availableCount() const
    {
        uint8_t c = 0;
        for (uint8_t i = 0; i < _n; i++) if (_e[i].available) c++;
        return c;
    }
    uint32_t stallDrops() const { return _stallDrops; }   // entries cut by the stall rule

    // ── GraphicsTransport ─────────────────────────────────────────────────────
    bool canSend() const override
    {
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t->canSend()) return true;
        return false;
    }

    void send(const uint8_t *data, uint16_t len) override
    {
        if (!data || len == 0) return;
        if (len > GFX_MAX_FRAME_BYTES) {
            Serial.printf("[Multi] send(): %u byte frame exceeds the %u byte limit -- dropped\n",
                          (unsigned)len, (unsigned)GFX_MAX_FRAME_BYTES);
            return;
        }
        for (uint8_t i = 0; i < _n; i++) {
            GraphicsTransport *t = _e[i].t;
            if (!t->canSend()) continue;
            if (!waitForRoom(i, len)) continue;     // entry was cut, skip it
            t->send(data, len);                     // whole frame, one call
        }
    }

    void flush() override
    {
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t->canSend()) _e[i].t->flush();
    }

    void reset() override
    {
        for (uint8_t i = 0; i < _n; i++) _e[i].t->reset();
    }

    void disconnectClient() override
    {
        for (uint8_t i = 0; i < _n; i++) _e[i].t->disconnectClient();
    }

    // ── Events ────────────────────────────────────────────────────────────────
    void onConnected(std::function<void()> cb) override              { _onConnected = cb; }
    void onDisconnected(std::function<void()> cb) override           { _onDisconnected = cb; }
    void onDisplayAvailable(std::function<void(bool)> cb) override   { _onAvailable = cb; }
    void onRedrawRequest(std::function<void()> cb) override          { _onRedraw = cb; }
    void onKey(std::function<void(uint8_t)> cb) override             { _onKey = cb; }
    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) override { _onTouch = cb; }

private:
    struct Entry {
        GraphicsTransport *t         = nullptr;
        volatile bool      connected = false;   // from the entry's own events
        volatile bool      available = false;
    };

    // Wait until entry i can take `len` bytes without blocking.  Returns false
    // if the entry was disconnected (stalled or gone).  Entries that cannot
    // report space (txSpace() == unknown) return true at once.
    bool waitForRoom(uint8_t i, uint16_t len)
    {
        GraphicsTransport *t = _e[i].t;
        size_t space = t->txSpace();
        if (space == (size_t)-1 || space >= len) return true;

        uint32_t lastProgress = millis();
        size_t   lastSpace    = space;
        while (true) {
            if (!t->canSend()) return false;
            space = t->txSpace();
            if (space >= len) return true;
            if (space > lastSpace) lastProgress = millis();   // it is draining
            lastSpace = space;
            if (millis() - lastProgress >= _stallMs) {
                Serial.printf("[Multi] entry %u made no progress for %u ms -- disconnecting it\n",
                              (unsigned)i, (unsigned)_stallMs);
                _stallDrops++;
                t->disconnectClient();
                return false;
            }
            delay(1);
        }
    }

    // ── Event aggregation ─────────────────────────────────────────────────────
    void entryConnected(uint8_t i)
    {
        _e[i].connected = true;
        if (_onConnected) _onConnected();
    }

    void entryDisconnected(uint8_t i)
    {
        bool wasAvailable;
        bool lastGone;
        {
            std::lock_guard<std::mutex> g(_m);
            _e[i].connected = false;
            wasAvailable    = _e[i].available;
            _e[i].available = false;
            lastGone = true;
            for (uint8_t k = 0; k < _n; k++) if (_e[k].connected) lastGone = false;
        }
        if (wasAvailable && availableCount() == 0 && _onAvailable) _onAvailable(false);
        if (lastGone && _onDisconnected) _onDisconnected();
    }

    void entryAvailable(uint8_t i, bool on)
    {
        bool fire = false;
        {
            std::lock_guard<std::mutex> g(_m);
            bool was = _e[i].available;
            _e[i].available = on;
            if (on) fire = true;                      // every join: repaint all
            else {
                fire = was;
                for (uint8_t k = 0; k < _n; k++) if (_e[k].available) fire = false;  // others remain
            }
        }
        if (fire && _onAvailable) _onAvailable(on);
    }

    void entryRedraw()
    {
        uint32_t now = millis();
        {
            std::lock_guard<std::mutex> g(_m);
            if (_haveRedraw && (now - _lastRedrawMs) < _redrawGapMs) return;
            _haveRedraw   = true;
            _lastRedrawMs = now;
        }
        if (_onRedraw) _onRedraw();
    }

    Entry    _e[MAX_ENTRIES];
    uint8_t  _n = 0;
    std::mutex _m;

    uint32_t _stallMs     = 2000;
    uint32_t _redrawGapMs = 300;
    uint32_t _lastRedrawMs = 0;
    bool     _haveRedraw   = false;
    volatile uint32_t _stallDrops = 0;

    std::function<void()>     _onConnected;
    std::function<void()>     _onDisconnected;
    std::function<void(bool)> _onAvailable;
    std::function<void()>     _onRedraw;
    std::function<void(uint8_t)> _onKey;
    std::function<void(uint8_t, int16_t, int16_t, uint8_t)> _onTouch;
};

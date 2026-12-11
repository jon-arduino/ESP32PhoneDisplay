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
//    onTouch / onKey  only from the INPUT OWNER (see below)
//
//  Input owner (stage 4)
//    One display owns input.  Input from any other display is DISCARDED on arrival: it is not
//    buffered and never reaches the sketch later.  The first display to send input becomes the
//    owner.  After the owner has been silent for the idle time (default 5 s) and has no finger
//    down, another display's next event takes over, and that first event is delivered.  So a
//    touch-down on a non-owner within the idle time is lost; the user touches again afterwards.
//    The owner is never replaced while its finger is down.  If the owner disconnects with a
//    finger down (or its finger-down goes silent for 2 x the idle time), the sketch gets a
//    touch-up so no stroke sticks; a disconnect releases ownership at once.
//    Keys and buttons follow the same rule.  setInputIdleMs(0) turns the rule off (every
//    display's input passes through, as in stage 1).  inputOwner() tells which entry owns input.
//
//  Protocol level and capabilities (stage 2)
//    When a display becomes available the library sends it GFX_CMD_VERSION_QUERY (from
//    the sketch task, before the next frame).  The answer (protocol major.minor and
//    GFX_CAP_* bits) is stored per entry.  protocolLevel() is the lowest level and caps()
//    the bits EVERY answering display has, so the sketch and the library only use what
//    all displays can show.  A display that does not answer is a protocol 1.0 device with
//    unknown features: it neither restricts nor extends anything (frames go as today).
//    No answer from anyone: caps() == GFX_CAPS_UNKNOWN, i.e. no restriction.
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
        t.onVersion([this, i](uint8_t major, uint8_t minor, uint32_t c) { entryVersion(i, major, minor, c); });
        t.onKey([this, i](uint8_t k)   { entryKey(i, k); });
        t.onTouch([this, i](uint8_t c, int16_t x, int16_t y, uint8_t z) { entryTouch(i, c, x, y, z); });
        return true;
    }

    // ── Settings ──────────────────────────────────────────────────────────────
    // An entry that accepts no bytes for this long is disconnected.
    void     setStallTimeoutMs(uint32_t ms) { _stallMs = ms; }
    uint32_t stallTimeoutMs() const         { return _stallMs; }

    // Input owner idle time: how long the owner must be silent (and have no finger down) before
    // another display can take over.  0 = no owner rule, all input passes through.
    void     setInputIdleMs(uint32_t ms)    { _inputIdleMs = ms; }
    uint32_t inputIdleMs() const            { return _inputIdleMs; }

    // Entry that owns input now, or -1 if nobody does (none yet, or idle long enough to be free).
    int8_t   inputOwner() const
    {
        int8_t o = _owner;
        if (o < 0 || !_e[o].connected) return -1;
        if (!_fingerDown && _inputIdleMs && (millis() - _lastInputMs) >= _inputIdleMs) return -1;
        return o;
    }
    uint32_t inputDiscarded() const         { return _inputDiscarded; }   // events ignored (not the owner)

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

    // Per entry: has the display answered the version query since it became available?
    bool     entryKnown(uint8_t i)  const { return i < _n && _e[i].known; }
    uint16_t entryLevel(uint8_t i)  const { return (i < _n && _e[i].known) ? _e[i].level : GFX_PROTOCOL_1_0; }
    uint32_t entryCaps(uint8_t i)   const { return (i < _n && _e[i].known) ? _e[i].caps  : GFX_CAPS_UNKNOWN; }

    // Combined view over the displays that answered (see header comment).
    uint16_t protocolLevel() const override
    {
        uint16_t lvl = 0xFFFF; bool any = false;
        for (uint8_t i = 0; i < _n; i++) if (_e[i].known && _e[i].available) { any = true; if (_e[i].level < lvl) lvl = _e[i].level; }
        return any ? lvl : GFX_PROTOCOL_1_0;
    }
    uint32_t caps() const override
    {
        uint32_t c = GFX_CAPS_UNKNOWN;
        for (uint8_t i = 0; i < _n; i++) if (_e[i].known && _e[i].available) c &= _e[i].caps;
        return c;
    }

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
        sendQueries();                              // before the frame (and so before any repaint)
        for (uint8_t i = 0; i < _n; i++) {
            GraphicsTransport *t = _e[i].t;
            if (!t->canSend()) continue;
            if (!waitForRoom(i, len)) continue;     // entry was cut, skip it
            t->send(data, len);                     // whole frame, one call
        }
    }

    void flush() override
    {
        sendQueries();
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
        volatile bool      queryPending = false; // send GFX_CMD_VERSION_QUERY at the next send()/flush()
        volatile bool      known     = false;    // the display answered the query
        volatile uint16_t  level     = GFX_PROTOCOL_1_0;
        volatile uint32_t  caps      = GFX_CAPS_UNKNOWN;
    };

    // Send the version query to entries that just became available.  Sketch task only.
    void sendQueries()
    {
        static const uint8_t q[4] = { 0xA5, 0x01, 0x00, GFX_CMD_VERSION_QUERY };
        for (uint8_t i = 0; i < _n; i++) {
            if (!_e[i].queryPending) continue;
            _e[i].queryPending = false;
            if (!_e[i].t->canSend()) continue;
            if (waitForRoom(i, sizeof(q))) {
                _e[i].t->send(q, sizeof(q));
                Serial.printf("[Multi] display %u: version query sent\n", (unsigned)i);
            }
        }
    }

    void entryVersion(uint8_t i, uint8_t major, uint8_t minor, uint32_t c)
    {
        _e[i].level = ((uint16_t)major << 8) | minor;
        _e[i].caps  = c;
        _e[i].known = true;
        Serial.printf("[Multi] display %u: link protocol %u.%u, features 0x%08X\n",
                      (unsigned)i, (unsigned)major, (unsigned)minor, (unsigned)c);
    }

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
                Serial.printf("[Multi] entry %u made no progress for %u ms (room %u, need %u) -- disconnecting it\n",
                              (unsigned)i, (unsigned)_stallMs, (unsigned)space, (unsigned)len);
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
            _e[i].known     = false;
            _e[i].queryPending = false;
            lastGone = true;
            for (uint8_t k = 0; k < _n; k++) if (_e[k].connected) lastGone = false;
        }
        releaseOwner(i);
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
            if (on) {
                fire = true;                          // every join: repaint all
                _e[i].known = false;                  // ask again: it may be a different display
                _e[i].queryPending = true;
            } else {
                _e[i].known = false;
                fire = was;
                for (uint8_t k = 0; k < _n; k++) if (_e[k].available) fire = false;  // others remain
            }
        }
        if (fire && _onAvailable) _onAvailable(on);
    }

    // ── Input owner ───────────────────────────────────────────────────────────
    // Decide whether an input event from entry i goes through.  Takes the lock for the decision,
    // delivers outside it.  The caller delivers only when this returns true.
    bool acceptInput(uint8_t i, bool isTouch, uint8_t cmd, int16_t x, int16_t y, bool &synthUp, int16_t &upX, int16_t &upY)
    {
        synthUp = false; upX = upY = 0;
        if (!_inputIdleMs) return true;                         // rule off
        uint32_t now = millis();
        bool takeover = false;
        {
            std::lock_guard<std::mutex> g(_m);
            // A finger that has been down far too long without any event is stale (lost touch-up).
            if (_owner >= 0 && _fingerDown && (now - _lastInputMs) >= 2 * _inputIdleMs) {
                synthUp = true; upX = _lastX; upY = _lastY;      // coordinates of the stale stroke
                _fingerDown = false;                            // let the new event decide below
            }
            bool free = (_owner < 0) || !_e[_owner].connected ||
                        (!_fingerDown && (now - _lastInputMs) >= _inputIdleMs);
            if (_owner == (int8_t)i) {
                // owner: through
            } else if (free) {
                takeover = true;
                _owner = (int8_t)i;
                _fingerDown = false;
            } else {
                _inputDiscarded++;
                return false;                                   // not the owner: discard, never buffer
            }
            _lastInputMs = now;
            if (isTouch) {
                if (cmd == BC_CMD_TOUCH_DOWN || cmd == BC_CMD_TOUCH_MOVE) { _fingerDown = true; _lastX = x; _lastY = y; }
                else if (cmd == BC_CMD_TOUCH_UP)                          { _fingerDown = false; }
            }
        }
        if (takeover) Serial.printf("[Multi] input: display %u took over\n", (unsigned)i);
        return true;
    }

    void entryTouch(uint8_t i, uint8_t c, int16_t x, int16_t y, uint8_t z)
    {
        bool synth; int16_t ux, uy;
        if (!acceptInput(i, true, c, x, y, synth, ux, uy)) return;
        if (synth && _onTouch) _onTouch(BC_CMD_TOUCH_UP, ux, uy, BC_TOUCH_Z_NONE);   // close the stale stroke
        if (_onTouch) _onTouch(c, x, y, z);
    }

    void entryKey(uint8_t i, uint8_t k)
    {
        bool synth; int16_t ux, uy;
        if (!acceptInput(i, false, 0, 0, 0, synth, ux, uy)) return;
        if (synth && _onTouch) _onTouch(BC_CMD_TOUCH_UP, ux, uy, BC_TOUCH_Z_NONE);
        if (_onKey) _onKey(k);
    }

    // An entry went away.  If it owned input, free it now, and end its stroke if a finger was down.
    void releaseOwner(uint8_t i)
    {
        bool synth = false;
        {
            std::lock_guard<std::mutex> g(_m);
            if (_owner != (int8_t)i) return;
            synth = _fingerDown;
            _owner = -1; _fingerDown = false;
        }
        Serial.printf("[Multi] input: display %u left, input is free\n", (unsigned)i);
        if (synth && _onTouch) _onTouch(BC_CMD_TOUCH_UP, _lastX, _lastY, BC_TOUCH_Z_NONE);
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

    uint32_t _inputIdleMs = 5000;
    volatile int8_t   _owner = -1;          // entry that owns input, -1 = nobody
    volatile bool     _fingerDown = false;  // the owner has a finger down
    volatile uint32_t _lastInputMs = 0;
    volatile int16_t  _lastX = 0, _lastY = 0;
    volatile uint32_t _inputDiscarded = 0;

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

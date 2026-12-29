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
//  A real TFT (any Adafruit_GFX display) is added with the same call:
//
//      Adafruit_ILI9341 tft(TFT_CS, TFT_DC);           // your own driver, set up as usual
//      multi.add(tft);                                 // that is all
//
//  The TFT is not a transport: ESP32PhoneDisplay makes every drawing call on it too, as a plain
//  Adafruit_GFX call, in the same order as it sends the frame to the phones.  Nothing is encoded,
//  decoded, mapped or buffered for it.  Rules:
//    * set the TFT up yourself (tft.begin(), tft.setRotation(...)) and pass its size to
//      display.begin(w, h); a size mismatch is reported once on Serial
//    * the TFT is always there: onDisplayAvailable(false) never fires while it is attached, and
//      onDisplayAvailable(true) fires once at start so the sketch paints it
//    * only one TFT can be attached; it is in addition to the 4 remote entries
//    * a real touch panel: multi.setLocalTouch(reader) (see below), no other call needed
//    * calls are made from the sketch task and take as long as the TFT needs, so a slow TFT slows
//      the sketch exactly as it would without any phone
//
//  Shared buffer
//    A transport that can read a shared log (shareLog(), see GraphicsTransport.h) gets each
//    frame from one buffer that they all read, instead of a copy of its own through send().
//    Together they count as one set of displays: a display joining one of them is painted from
//    the history, and the sketch hears onConnected/onDisplayAvailable(true) again only if the
//    history could not paint it.  The slowest one makes send() wait, up to GfxLog::WAIT_MS
//    (10 s, not the stall limit below), and is then dropped.  Other transports are unaffected.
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
//    onDisplayAvailable(true)   every time any display becomes available (but see Shared buffer)
//                               (the sketch repaints; all displays get it)
//    onDisplayAvailable(false)  when no display is available any more
//    onRedrawRequest  from any display, at most once per redrawMinGapMs()
//    onTouch / onKey  only from the INPUT OWNER (see below)
//
//  Input owner (stage 4)
//    One display owns input.  Input from any other display is DISCARDED on arrival: it is not
//    buffered and never reaches the sketch later.  The first display to send input becomes the
//    owner.  After the owner has been silent for the idle time (default 2 s) and has no finger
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

#include "../GfxInputOwner.h"
#include "../GfxLog.h"
#include "../GraphicsTransport.h"
#include "../GraphicsProtocol.h"
#include <memory>
#include <mutex>

class MultiTransport : public GraphicsTransport
{
public:
    static constexpr uint8_t MAX_ENTRIES = 4;

    ~MultiTransport() override { if (_log) _log->repaint = nullptr; }   // the transports may outlive it

    // Add a transport (before its begin()).  Returns false when full or when
    // the same transport is added twice.
    bool add(GraphicsTransport &t)
    {
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t == &t) return false;
        if (_n >= MAX_ENTRIES) return false;
        uint8_t i = _n++;
        _e[i].t = &t;
        offerLog(i);

        t.onConnected([this, i]()      { entryConnected(i); });
        t.onDisconnected([this, i]()   { entryDisconnected(i); });
        t.onDisplayAvailable([this, i](bool on) { entryAvailable(i, on); });
        t.onRedrawRequest([this]()     { entryRedraw(); });
        t.onVersion([this, i](uint8_t major, uint8_t minor, uint32_t c) { entryVersion(i, major, minor, c); });
        t.onKey([this, i](uint8_t k)   { entryKey(i, k); });
        t.onTouch([this, i](uint8_t c, int16_t x, int16_t y, uint8_t z) { entryTouch(i, c, x, y, z); });
        t.onPixelReply([this, i](uint8_t, uint8_t cmd, const uint8_t *p, size_t n) {
            if (_onPixel) _onPixel(i, cmd, p, n);              // source = entry number
        });
        t.onFontReply([this, i](uint8_t, const uint8_t *p, size_t n) {
            if (_onFontReply) _onFontReply(i, p, n);            // source = entry number
        });
        return true;
    }

    // Attach a real display (see header).  Returns false if one is attached already.
    bool add(Adafruit_GFX &tft)
    {
        if (_local) return false;
        _local = &tft;
        _localId = gfxNewDisplayId();
        _localSince = millis();
        _e[LOCAL].t         = nullptr;
        _e[LOCAL].connected = true;
        _e[LOCAL].available = true;
        return true;
    }

    // Real touch panel on the attached display.  The reader returns true while the panel is
    // touched and sets x, y in the TFT's CURRENT pixels (the same space as the drawing calls).
    // It is polled whenever the sketch calls RemoteTouchScreen::getPoint()/touched()/available(),
    // so the sketch needs no extra call, and its events follow the same input-owner rule as the
    // phones (the TFT is "display TFT").  Moves are reported at most every moveIntervalMs.
    void setLocalTouch(std::function<bool(int16_t &x, int16_t &y)> reader, uint16_t moveIntervalMs = 30)
    {
        _localTouch = reader;
        _localMoveMs = moveIntervalMs;
    }

    // A physical button on the TFT board, as if a toolbar button was pressed (BC_CMD_KEY1/KEY2).
    void localKey(uint8_t key) { if (_local) entryKey(LOCAL, key); }

    bool hasLocalDisplay() const { return _local != nullptr; }

    // ── Settings ──────────────────────────────────────────────────────────────
    // An entry that accepts no bytes for this long is disconnected.
    void     setStallTimeoutMs(uint32_t ms) { _stallMs = ms; }
    uint32_t stallTimeoutMs() const         { return _stallMs; }

    // Input owner idle time: how long the owner must be silent (and have no finger down) before
    // another display can take over.  0 = no owner rule, all input passes through.
    void     setInputIdleMs(uint32_t ms)    { _input.setIdleMs(ms); }
    uint32_t inputIdleMs() const            { return _input.idleMs(); }

    // Entry that owns input now, or -1 if nobody does (none yet, or idle long enough to be free).
    int8_t   inputOwner() const
    {
        int o = _input.owner(millis());
        return (o >= 0 && _e[o].connected) ? (int8_t)o : -1;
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

    // Font cache questions go to every connected remote display (the attached TFT draws fonts
    // directly and is never asked).  source = entry number.
    uint32_t replySources() const override
    {
        uint32_t m = 0;
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t->canSend()) m |= 1u << i;
        return m;
    }
    uint32_t sourceCaps(uint8_t source) const override { return entryCaps(source); }

    // ── GraphicsTransport ─────────────────────────────────────────────────────
    bool canSend() const override
    {
        if (_local) return true;                    // a real display is always there
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t->canSend()) return true;
        return false;
    }

    void send(const uint8_t *data, uint16_t len) override
    {
        announceLocal();
        if (!data || len == 0) return;
        if (len > GFX_MAX_FRAME_BYTES) {
            Serial.printf("[Multi] send(): %u byte frame exceeds the %u byte limit -- dropped\n",
                          (unsigned)len, (unsigned)GFX_MAX_FRAME_BYTES);
            return;
        }
        sendQueries();                              // before the frame (and so before any repaint)
        const bool read = gfxIsReadRequest(data, len);
        // Once for all that share the log, with or without displays (it is the history too).
        if (!read && _log && _log->capacity() >= len) _log->write(data, len);
        for (uint8_t i = 0; i < _n; i++) {
            if (read && _readEntry >= 0 && i != _readEntry) continue;
            GraphicsTransport *t = _e[i].t;
            if (_e[i].shares) {
                if (read && t->canSend()) t->send(data, len);   // for one display, not for the log
                continue;
            }
            if (!t->canSend()) {
                if (t->keepsHistory()) t->send(data, len);   // no display: record only, never waits
                continue;
            }
            if (!waitForRoom(i, len)) continue;     // entry was cut, skip it
            t->send(data, len);                     // whole frame, one call
        }
    }

    Adafruit_GFX *localDisplay() override { return _local; }

    bool keepsHistory() const override
    {
        for (uint8_t i = 0; i < _n; i++) if (_e[i].t->keepsHistory()) return true;
        return false;
    }

    // Poll the real touch panel (sketch task).  Called from RemoteTouchScreen.
    void pollInput() override
    {
        announceLocal();
        if (!_localTouch || !_local) return;
        int16_t x = 0, y = 0;
        bool down = _localTouch(x, y);
        uint32_t now = millis();
        if (down) {
            if (!_lDown) {
                _lDown = true; _lx = x; _ly = y; _lMs = now;
                entryTouch(LOCAL, BC_CMD_TOUCH_DOWN, x, y, BC_TOUCH_Z_CONTACT);
            } else if ((x != _lx || y != _ly) && (now - _lMs) >= _localMoveMs) {
                _lx = x; _ly = y; _lMs = now;
                entryTouch(LOCAL, BC_CMD_TOUCH_MOVE, x, y, BC_TOUCH_Z_CONTACT);
            }
        } else if (_lDown) {
            _lDown = false;
            entryTouch(LOCAL, BC_CMD_TOUCH_UP, _lx, _ly, BC_TOUCH_Z_NONE);
        }
    }

    void flush() override
    {
        announceLocal();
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
    // +1 whenever any display connects or becomes available (every join), so fonts are re-sent.
    uint32_t linkEpoch() const override { return _linkEpoch; }

    void onConnected(std::function<void()> cb) override              { _onConnected = cb; }
    void onDisconnected(std::function<void()> cb) override           { _onDisconnected = cb; }
    void onDisplayAvailable(std::function<void(bool)> cb) override   { _onAvailable = cb; }
    void onRedrawRequest(std::function<void()> cb) override          { _onRedraw = cb; }
    void onKey(std::function<void(uint8_t)> cb) override             { _onKey = cb; }
    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) override { _onTouch = cb; }
    // Readback answers from every display, tagged with the entry number.  ESP32PhoneDisplay
    // takes the first display that answers a request and ignores the others.  The attached TFT
    // cannot be read back.
    void onPixelReply(PixelReplyFn cb) override { _onPixel = cb; }
    // Every entry's displays, then the attached TFT.
    uint8_t displays(GfxDisplayInfo *list, uint8_t max) override
    {
        uint8_t n = 0;
        const int owner = _input.owner(millis());
        for (uint8_t i = 0; i < _n; i++) {
            const uint8_t k = _e[i].t->displays(list + n, max - n);
            for (uint8_t j = n; j < n + k; j++) {
                GfxDisplayInfo &d = list[j];
                d.hasInput = d.hasInput && owner == i;
                if (d.caps == GFX_CAPS_UNKNOWN && _e[i].known) {
                    d.caps = _e[i].caps;
                    d.protocol = _e[i].level;
                    d.canCapture = (d.caps & GFX_CAP_READBACK) != 0;
                }
            }
            n += k;
        }
        if (_local && n < max) {
            GfxDisplayInfo d;
            d.id = _localId;
            d.type = GfxDisplayType::Tft;
            strncpy(d.name, "TFT", sizeof(d.name) - 1);
            d.connectedMs = millis() - _localSince;
            d.hasInput = owner == LOCAL;
            d.canCapture = false;                 // the library only draws to it
            list[n++] = d;
        }
        return n;
    }
    // A read request then goes only to the entry that has this display.
    void setReader(uint32_t id) override
    {
        _readEntry = -1;
        GfxDisplayInfo d[GFX_MAX_DISPLAYS];
        for (uint8_t i = 0; id && i < _n; i++) {
            const uint8_t k = _e[i].t->displays(d, GFX_MAX_DISPLAYS);
            for (uint8_t j = 0; j < k; j++) if (d[j].id == id) _readEntry = i;
        }
        for (uint8_t i = 0; i < _n; i++) _e[i].t->setReader(_readEntry == i ? id : 0);
    }

    // Font cache answers from every display, tagged with the entry number.
    void onFontReply(FontReplyFn cb) override { _onFontReply = cb; }

private:
    struct Entry {
        GraphicsTransport *t         = nullptr;
        bool               shares    = false;   // reads _log
        volatile bool      connected = false;   // from the entry's own events
        volatile bool      available = false;
        volatile bool      queryPending = false; // send GFX_CMD_VERSION_QUERY at the next send()/flush()
        volatile bool      known     = false;    // the display answered the query
        volatile uint16_t  level     = GFX_PROTOCOL_1_0;
        volatile uint32_t  caps      = GFX_CAPS_UNKNOWN;
    };

    // The log is made for the first transport that wants it, so others cost no memory.
    void offerLog(uint8_t i)
    {
        std::shared_ptr<GfxLog> log = _log ? _log : std::make_shared<GfxLog>();
        if (!_e[i].t->shareLog(log)) return;
        _e[i].shares = true;
        if (_log) return;
        _log = log;
        _log->repaint = [this]() { repaintAll(); };
    }

    // Is another entry that reads the log connected (or showing)?  Caller holds _m.
    bool sharedWith(uint8_t i, bool showing) const
    {
        if (!_e[i].shares) return false;
        for (uint8_t k = 0; k < _n; k++)
            if (k != i && _e[k].shares && (showing ? _e[k].available : _e[k].connected)) return true;
        return false;
    }

    // A display joined that the history could not paint: the sketch draws again, for everyone.
    void repaintAll()
    {
        _linkEpoch = _linkEpoch + 1;                          // fonts too
        if (_onAvailable)    _onAvailable(true);
        else if (_onRedraw)  _onRedraw();
        else if (_onConnected) _onConnected();
    }

    // The attached TFT is available from the start: tell the sketch once (from the sketch task,
    // so its repaint flag is set after it has installed its callbacks) so it paints the TFT.
    void announceLocal()
    {
        if (_local && !_localAnnounced && _onAvailable) {
            _localAnnounced = true;
            _onAvailable(true);
        }
    }

    static void nameOf(uint8_t i, char *out, size_t n)
    {
        if (i == LOCAL) snprintf(out, n, "TFT"); else snprintf(out, n, "%u", (unsigned)i);
    }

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
        {
            std::lock_guard<std::mutex> g(_m);
            _e[i].connected = true;
            if (sharedWith(i, false)) return;                 // it gets the history: nothing to redraw
        }
        _linkEpoch = _linkEpoch + 1;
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
        if (wasAvailable && availableCount() == 0 && !_local && _onAvailable) _onAvailable(false);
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
                fire = !sharedWith(i, true);          // every join: repaint all (the log paints its own)
                if (fire) _linkEpoch = _linkEpoch + 1;   // ...and send fonts again
                // A transport sharing the log asks each of its displays itself.
                if (!_e[i].shares) { _e[i].known = false; _e[i].queryPending = true; }
            } else {
                if (!_e[i].shares) _e[i].known = false;
                fire = was;
                for (uint8_t k = 0; k < _n; k++) if (_e[k].available) fire = false;  // others remain
                if (_local) fire = false;                                           // the TFT is always there
            }
        }
        if (fire && _onAvailable) _onAvailable(on);
    }

    // ── Input owner (the rule is in GfxInputOwner) ────────────────────────────
    // Takes the lock for the decision, delivers outside it.  cmd is 0 for a key.
    bool acceptInput(uint8_t i, uint8_t cmd, int16_t x, int16_t y)
    {
        GfxInputOwner::Result r;
        {
            std::lock_guard<std::mutex> g(_m);
            const uint32_t now = millis();
            r = cmd ? _input.touch(i, cmd, x, y, now) : _input.key(i, now);
            if (!r.accept) _inputDiscarded++;                    // not the owner: discard, never buffer
        }
        if (r.lift && _onTouch) _onTouch(BC_CMD_TOUCH_UP, r.liftX, r.liftY, BC_TOUCH_Z_NONE);   // close the stale stroke
        if (r.tookOver && _input.idleMs()) { char nm[8]; nameOf(i, nm, sizeof nm); Serial.printf("[Multi] input: display %s took over\n", nm); }
        return r.accept;
    }

    void entryTouch(uint8_t i, uint8_t c, int16_t x, int16_t y, uint8_t z)
    {
        if (acceptInput(i, c, x, y) && _onTouch) _onTouch(c, x, y, z);
    }

    void entryKey(uint8_t i, uint8_t k)
    {
        if (acceptInput(i, 0, 0, 0) && _onKey) _onKey(k);
    }

    // An entry went away.  If it owned input, free it now, and end its stroke if a finger was down.
    void releaseOwner(uint8_t i)
    {
        GfxInputOwner::Result r;
        {
            std::lock_guard<std::mutex> g(_m);
            r = _input.release(i);
        }
        if (!r.accept) return;
        { char nm[8]; nameOf(i, nm, sizeof nm); Serial.printf("[Multi] input: display %s left, input is free\n", nm); }
        if (r.lift && _onTouch) _onTouch(BC_CMD_TOUCH_UP, r.liftX, r.liftY, BC_TOUCH_Z_NONE);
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

    static constexpr uint8_t LOCAL = MAX_ENTRIES;       // slot of the attached real display
    Entry    _e[MAX_ENTRIES + 1];
    uint8_t  _n = 0;
    std::shared_ptr<GfxLog> _log;                       // for the entries that share it
    Adafruit_GFX *_local = nullptr;
    uint32_t _localId = 0, _localSince = 0;
    int8_t   _readEntry = -1;                           // where read requests go, -1 = everywhere
    std::function<bool(int16_t &, int16_t &)> _localTouch;
    uint16_t _localMoveMs = 30;
    bool     _lDown = false;
    int16_t  _lx = 0, _ly = 0;
    uint32_t _lMs = 0;
    bool     _localAnnounced = false;
    std::mutex _m;

    GfxInputOwner _input;
    volatile uint32_t _inputDiscarded = 0;

    uint32_t _stallMs     = 2000;
    uint32_t _redrawGapMs = 300;
    uint32_t _lastRedrawMs = 0;
    bool     _haveRedraw   = false;
    volatile uint32_t _stallDrops = 0;
    volatile uint32_t _linkEpoch  = 0;

    std::function<void()>     _onConnected;
    std::function<void()>     _onDisconnected;
    std::function<void(bool)> _onAvailable;
    std::function<void()>     _onRedraw;
    std::function<void(uint8_t)> _onKey;
    std::function<void(uint8_t, int16_t, int16_t, uint8_t)> _onTouch;
    PixelReplyFn _onPixel;
    FontReplyFn  _onFontReply;
};

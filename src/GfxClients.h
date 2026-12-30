#pragma once
// -----------------------------------------------------------------------------
//  GfxClients - several displays on one transport, showing the same picture
//
//  The transport only says who arrived and left and hands over what they sent; it gives
//  GfxClients a GfxClientLink to move bytes.  Everything else is here:
//    * one shared buffer (GfxLog), each client with its own read position
//    * a new client is painted from the history while the others carry on
//    * a full buffer makes send() wait; a client that makes no room is closed
//    * pings, and closing clients that have gone silent
//    * one client at a time has touch and keys (GfxInputOwner)
//    * a readback request goes to one client only: the one asked for with setReader(), or else
//      the longest connected of those showing
//    * the sketch hears of the first and last client, not of each one
//
//  Threads: add(), remove() and receive() come from the transport's network task, send()
//  from the sketch, drain() and service() from any.  Callbacks run on the caller's task.
// -----------------------------------------------------------------------------
#include <Arduino.h>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
#include "BackChannelParser.h"
#include "GfxInputOwner.h"
#include "GfxLog.h"
#include "GfxMemory.h"
#include "GraphicsProtocol.h"
#include "GraphicsTransport.h"

// How GfxClients reaches one client.  id is whatever the transport passed to add().
class GfxClientLink {
public:
    virtual ~GfxClientLink() = default;
    // Can take a piece now.  Say no while a couple are still waiting to go out: that is what
    // limits the memory they use.
    virtual bool ready(uint32_t id) = 0;
    virtual bool write(uint32_t id, const uint8_t *data, size_t len) = 0;       // false: bytes are lost
    virtual void close(uint32_t id) = 0;                                        // remove() follows
};

class GfxClients : private GfxLog::User {
public:
    static constexpr int      MAX     = 4;
    static constexpr uint32_t WAIT_MS = GfxLog::WAIT_MS;
    static constexpr uint32_t DEAD_MS = 9000;    // no inbound byte (pongs arrive every 3 s): gone
    static constexpr uint32_t PING_MS = 3000;
    // Output goes in pieces this size: whoever sends them (the WebSocket server does) makes its
    // own copy, and a small piece is one that a plain ESP32 can still find memory for.
    static constexpr size_t   CHUNK   = 2048;
    static constexpr size_t   SEND_RESERVE = 6144;    // free memory left alone when sending a piece
    static constexpr size_t   JOIN_ROOM = 4096, JOIN_RESERVE = 12288;   // to accept another client

    struct Stats {                               // diagnostics
        volatile uint32_t bytesIn = 0, bytesOut = 0, dropFrames = 0, stalls = 0, maxFill = 0, skipDrains = 0, sendFails = 0;
    };

    // tag starts the log lines, e.g. "[Web]".
    // It has a buffer of its own until share() gives it another.
    GfxClients(GfxClientLink &link, const char *tag) : _link(link), _tag(tag)
    {
        _log->attach(*this);
        wire();
    }
    ~GfxClients() override
    {
        _log->detach(*this);
        std::lock_guard<std::mutex> g(_log->mutex);
        for (int i = 0; i < MAX; i++) if (_c[i].used) unread(i);
    }

    // The buffer it takes may be smaller than asked for; capacity() tells what it got.
    bool begin(size_t capacity) { return _begun = _log->begin(capacity); }
    size_t capacity() const     { return _log->capacity(); }

    // Read from a log that other sets of clients read too; whoever owns it writes each frame to it
    // once and does not call send() for it here (read requests still come through send()).
    // Only before begin() and the first client.
    bool share(const std::shared_ptr<GfxLog> &log)
    {
        if (!log || _begun || _count) return false;
        _log->detach(*this);
        _log = log;
        _log->attach(*this);
        return true;
    }

    // ── Clients ───────────────────────────────────────────────────────────────
    // Returns false when all places are taken: the transport should refuse the newcomer.
    // address names it in displays(), e.g. its IP address.
    bool add(uint32_t id, const char *address = "")
    {
        int i = 0;
        while (i < MAX && _c[i].used) i++;
        if (i == MAX) return false;
        {
            std::lock_guard<std::mutex> g(_log->mutex);
            if (_log->ring.readers() == GfxSharedBuffer::MAX_READERS) return false;    // others sharing the buffer have them all
        }
        if (_count && !gfxRoomFor(JOIN_ROOM, JOIN_RESERVE)) {          // the first is always taken
            Serial.printf("%s not enough memory for another client\n", _tag);
            return false;
        }
        const bool first = _count == 0;
        Client &c = _c[i];
        c.parser.reset();
        c.head = 0;
        c.pingDue = false;
        c.askDue = false;
        c.serial = gfxNewDisplayId();
        c.heard = 0;
        c.reqLen = 0;
        c.level = GFX_PROTOCOL_1_0;
        c.caps = GFX_CAPS_UNKNOWN;
        c.since = millis();
        c.taken = 0;
        c.movedMs = millis();
        c.number = 1;                           // the lowest free one at this address
        for (bool taken = true; taken; ) {
            taken = false;
            for (int k = 0; k < MAX; k++)
                if (k != i && _c[k].used && _c[k].number == c.number && !strncmp(_c[k].address, address, sizeof(c.address) - 1)) { c.number++; taken = true; }
        }
        strncpy(c.address, address, sizeof(c.address) - 1);
        c.address[sizeof(c.address) - 1] = 0;
        {
            std::lock_guard<std::mutex> g(_log->mutex);
            c.used = true;
            c.id = id;
            c.joining = true;
            c.visible = false;
            c.lastInMs = millis();
            paint(i);
            _count = _count + 1;
        }
        if (first) _linkEpoch = _linkEpoch + 1;
        if (first && _onConnected) _onConnected();
        return true;
    }

    // Returns false if id is not a client (e.g. one that was refused).
    bool remove(uint32_t id)
    {
        const InCallback here;                                // may call the sketch
        const int i = find(id);
        if (i < 0) return false;
        const bool wasVisible = _c[i].visible;
        forget(i);
        if (wasVisible && !shownByOthers(i) && _count && _onAvailable) _onAvailable(false);
        if (!_count && _onDisconnected) _onDisconnected();
        return true;
    }

    // Bytes from a client.
    void receive(uint32_t id, const uint8_t *data, size_t len)
    {
        const InCallback here;                                // may call the sketch
        const int i = find(id);
        if (i < 0) return;
        _c[i].lastInMs = millis();
        _c[i].heard += len;
        _c[i].parser.feed(data, len);
    }

    int  count() const     { return _count; }
    bool connected() const { return _count > 0; }

    void closeAll(const char *why)
    {
        for (int i = 0; i < MAX; i++) drop(i, why);
    }

    // For a transport that has stopped draining: only the clients furthest behind are closed.
    void closeSlowest(const char *why)
    {
        size_t behind[MAX] = {}, most = 0;
        {
            std::lock_guard<std::mutex> g(_log->mutex);
            for (int i = 0; i < MAX; i++) {
                if (_c[i].used) behind[i] = _log->ring.pending(_c[i].reader);
                if (behind[i] > most) most = behind[i];
            }
        }
        for (int i = 0; i < MAX; i++) if (behind[i] == most) drop(i, why);
    }

    // ── Output ────────────────────────────────────────────────────────────────
    // One whole frame.  Recorded even with no client, to paint the next one.
    void send(const uint8_t *data, uint16_t len)
    {
        if (!_begun) return;
        if (gfxIsReadRequest(data, len)) { request(data, len); return; }
        if (len > _log->ring.capacity()) {                      // could never fit: refuse instead of stalling and dropping the clients
            Serial.printf("%s send(): %u byte frame exceeds the %u byte buffer -- dropped\n", _tag, (unsigned)len, (unsigned)_log->ring.capacity());
            _stats.dropFrames = _stats.dropFrames + 1;
            return;
        }
        _log->write(data, len);
    }

    // Give each client what is waiting for it, a piece at a time while it says it is ready.
    void drain()
    {
        if (!_count || !lockSend()) { if (_count) _stats.skipDrains = _stats.skipDrains + 1; return; }
        std::lock_guard<std::mutex> s(_sending, std::adopt_lock);
        for (int i = 0; i < MAX; i++) {
            Client &c = _c[i];
            while (c.used && _link.ready(c.id)) {                    // else keep buffering
                const size_t n = take(c);
                if (!n) break;
                _stats.bytesOut = _stats.bytesOut + n;
                if (!_link.write(c.id, _out, n)) {                  // piece lost: the picture is now wrong,
                    _stats.sendFails = _stats.sendFails + 1;        // so drop it; it reconnects
                    drop(i, "send failed");                         // and is painted again
                    break;
                }
                follow(c, _out, n);
                sendPing(c);
            }
            sendPing(c);
            checkStall(i);
        }
    }

    // Send, and wait until the fastest display has what was waiting.  With a shared log that is
    // the fastest of all that read it, whichever transport it is on (GfxLog::flushWait).
    // Not from inside a callback: that is the network task, which has to keep running for a
    // display to take anything, so there it only sends what it can.
    void flushWait() { if (InCallback::depth()) drain(); else _log->flushWait(); }

    // Call often from the transport's task: closes silent clients and pings the rest.
    void service()
    {
        for (int i = 0; i < MAX; i++) {                              // vanished without a close
            Client &c = _c[i];
            const uint32_t last = c.lastInMs;                        // read first: it may move while we look
            if (c.used && millis() - last > _deadMs) {
                Serial.printf("%s nothing heard from a client for %u ms (%u bytes from it since it joined)\n",
                              _tag, (unsigned)(millis() - last), (unsigned)c.heard);
                c.lastInMs = millis();                               // give the close time to complete
                drop(i, "no data");
            }
        }
        if (_count && millis() - _lastPingMs >= _pingMs) {
            ping();
            _lastPingMs = millis();
        }
    }

    // Free room in the buffer, never waits.
    size_t txSpace() const
    {
        if (!_count) return 0;
        std::lock_guard<std::mutex> g(_log->mutex);
        return _log->ring.freeSpace();
    }

    // Throw away what is waiting to be sent.
    void clear() { _log->clear(); }

    // +1 when fonts must be sent again.
    uint32_t     linkEpoch() const { return _linkEpoch; }
    const Stats &stats() const
    {
        _stats.bytesIn = _log->bytesIn;        // the log's: shared ones count once for all
        _stats.stalls  = _log->stalls;
        _stats.maxFill = _log->maxFill;
        return _stats;
    }

    // ── Events and input ──────────────────────────────────────────────────────
    // 0 = take input from all of them.
    void setInputIdleMs(uint32_t ms) { _input.setIdleMs(ms); }

    void onConnected(std::function<void()> cb)             { _onConnected = cb; }
    void onDisconnected(std::function<void()> cb)          { _onDisconnected = cb; }
    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) { _onTouch = cb; }
    void onKey(std::function<void(uint8_t)> cb)            { _onKey = cb; }
    void onRedrawRequest(std::function<void()> cb)         { _onRedraw = cb; }
    void onDisplayAvailable(std::function<void(bool)> cb)  { _onAvailable = cb; }
    void onVersion(std::function<void(uint8_t, uint8_t, uint32_t)> cb) { _onVersion = cb; }
    // ── Heartbeat ─────────────────────────────────────────────────────────────
    void setHeartbeat(uint32_t pingMs, uint32_t deadMs)    { _pingMs = pingMs; _deadMs = deadMs; }
    void onPingSent(std::function<void()> cb)              { _onPingSent = cb; }   // to time the answer
    void onPong(std::function<void()> cb)                  { _onPong = cb; }
    // What has come in from all clients, those that have gone too.
    BackChannelParser::Stats parserStats() const
    {
        BackChannelParser::Stats sum;
        for (const Client &c : _c) {
            const BackChannelParser::Stats s = c.parser.getStats();
            sum.key1 += s.key1; sum.key2 += s.key2; sum.touch += s.touch; sum.pong += s.pong;
            sum.redrawRequests += s.redrawRequests; sum.displayAvailable += s.displayAvailable;
            sum.syncErrors += s.syncErrors; sum.overruns += s.overruns; sum.invalidFrames += s.invalidFrames;
            sum.versionReplies += s.versionReplies; sum.pixelReplies += s.pixelReplies;
            sum.fontReplies += s.fontReplies; sum.unknownCmds += s.unknownCmds;
        }
        return sum;
    }
    void resetParserStats()                                { for (Client &c : _c) c.parser.resetStats(); }
    // ── Displays and readback ─────────────────────────────────────────────────
    uint8_t displays(GfxDisplayInfo *list, uint8_t max, GfxDisplayType type)
    {
        std::lock_guard<std::mutex> g(_log->mutex);
        const int owner = _input.owner(millis());
        uint8_t n = 0;
        for (int i = 0; i < MAX && n < max; i++) {
            const Client &c = _c[i];
            if (!c.used) continue;
            GfxDisplayInfo d;
            d.id = c.serial;
            d.type = type;
            strncpy(d.name, c.address[0] ? c.address : gfxDisplayTypeName(type), sizeof(d.name) - 1);
            d.number = c.number;
            d.connectedMs = millis() - c.since;
            d.visible = c.visible;
            d.hasInput = owner == i;
            d.protocol = c.level;
            d.caps = c.caps;
            d.canCapture = (c.caps & GFX_CAP_READBACK) != 0;
            list[n++] = d;
        }
        return n;
    }
    // Read requests go to this client (GfxDisplayInfo::id) alone; 0 = pick one.
    void setReader(uint32_t id) { _target = id; }

    // The clients answer as one, source 0.  A read request goes to one of them; readerId() says
    // which (0 = none yet).
    void onPixelReply(GraphicsTransport::PixelReplyFn cb)  { _onPixel = cb; }
    uint32_t readerId() const                              { return _reader; }
    void onFontReply(GraphicsTransport::FontReplyFn cb)    { _onFont = cb; }

private:
    // Set while this task is inside one of the calls the network task makes, for flushWait().
    struct InCallback {
        static int &depth() { static thread_local int d = 0; return d; }
        InCallback()  { depth()++; }
        ~InCallback() { depth()--; }
    };

    struct Client {
        bool     used = false;
        uint32_t id = 0;
        uint32_t serial = 0;                  // counts up with each arrival: lower = connected longer
        uint32_t heard = 0;                   // bytes received from it
        uint32_t since = 0;                   // millis() when it joined
        char     address[24] = {0};
        uint8_t  number = 1;                  // which one at its address
        uint16_t level = GFX_PROTOCOL_1_0;
        uint32_t caps = GFX_CAPS_UNKNOWN;
        uint8_t  req[16];                     // a read request for this client only...
        size_t   reqLen = 0, reqAfter = 0;    // ...and the bytes to send it before that
        int      reader = -1;                 // its place in _log->ring, -1 = dropped, being closed
        std::vector<uint8_t> join;            // what it gets before anything else
        size_t   joinAt = 0;                  // ...and how much of that has gone
        uint32_t taken = 0;                   // bytes of picture handed on for it
        uint32_t movedMs = 0;                 // when it last took some, or had nothing to take
        bool     painted = false;             // the history covered the whole picture
        bool     joining = false;             // has not said it is showing yet
        bool     visible = false;             // page in front (AVAILABLE)
        volatile uint32_t lastInMs = 0;       // millis() of the last inbound byte
        BackChannelParser parser;             // one each: their bytes must not mix
        // Where its outgoing stream stands, so that a ping never lands inside a frame.
        uint8_t  head = 0, headLo = 0;        // bytes of a frame header gone, and its low length byte
        uint16_t left = 0;                    // bytes of the frame still to go
        bool     pingDue = false;             // send one at the next frame boundary
        bool     askDue = false;              // the same for a version query
    };

    void wire()
    {
        for (int i = 0; i < MAX; i++) {
            BackChannelParser &p = _c[i].parser;
            p.onTouch([this, i](uint8_t cmd, int16_t x, int16_t y, uint8_t z) {
                const GfxInputOwner::Result r = _input.touch(i, cmd, x, y, millis());
                if (!r.accept) return;
                lift(r);
                if (_onTouch) _onTouch(cmd, x, y, z);
            });
            p.onKey([this, i](uint8_t k) {
                const GfxInputOwner::Result r = _input.key(i, millis());
                if (!r.accept) return;
                lift(r);
                if (_onKey) _onKey(k);
            });
            p.onPong([this]() { if (_onPong) _onPong(); });
            p.onDisplayAvailable([this, i](bool on) { availability(i, on); });
            p.onRedrawRequest([this, i]() {                 // back in front; the others never lost it
                if (!shownByOthers(i) && !_log->shownElsewhere(*this) && _onRedraw) _onRedraw();
            });
            p.onVersion([this, i](uint8_t major, uint8_t minor, uint32_t caps) {
                _c[i].level = (uint16_t)((major << 8) | minor);
                _c[i].caps = caps;
                if (_onVersion) _onVersion(major, minor, caps);
            });
            p.onPixelReply([this, i](uint8_t cmd, const uint8_t *d, size_t n) {
                if (_onPixel && _c[i].serial == _reader) _onPixel(0, cmd, d, n);
            });
            p.onFontReply([this](const uint8_t *d, size_t n) {
                if (!_onFont) return;
                // With several clients, one keeping a font says nothing about the others: say no.
                if (_log->ring.readers() > 1 && n == 2) { const uint8_t none[2] = {d[0], 0}; _onFont(0, none, 2); }
                else _onFont(0, d, n);
            });
        }
    }

    // Move the next piece for a client into _out.  Returns 0 when there is none, or no memory to
    // send it with just now; nothing is lost then, it goes later.
    size_t take(Client &c)
    {
        std::lock_guard<std::mutex> g(_log->mutex);
        const bool joining = c.joinAt < c.join.size();
        size_t n = joining ? c.join.size() - c.joinAt : _log->ring.pending(c.reader);
        if (n > CHUNK) n = CHUNK;
        if (c.reqLen) {                              // a read request waits for what was drawn before it
            if (!c.reqAfter) {
                const size_t r = c.reqLen;
                memcpy(_out, c.req, r);
                c.reqLen = 0;
                return r;
            }
            if (n > c.reqAfter) n = c.reqAfter;
        }
        // A ping or query is waiting: stop at the end of this frame.
        if (c.pingDue || c.askDue) { const size_t to = c.head < 3 ? 3 - c.head : c.left; if (n > to) n = to; }
        if (!n || !gfxRoomFor(n, SEND_RESERVE)) return 0;
        if (c.reqLen) c.reqAfter -= n;
        c.taken += (uint32_t)n;
        c.movedMs = millis();
        if (!joining) return _log->ring.read(c.reader, _out, n);
        memcpy(_out, c.join.data() + c.joinAt, n);
        c.joinAt += n;
        if (c.joinAt == c.join.size()) { std::vector<uint8_t>().swap(c.join); c.joinAt = 0; }
        return n;
    }

    // Bytes of picture not yet handed on.  Caller holds the log's mutex.
    size_t waiting(const Client &c) const { return c.join.size() - c.joinAt + _log->ring.pending(c.reader); }

    void checkStall(int i)
    {
        Client &c = _c[i];
        if (!c.used) return;
        {
            std::lock_guard<std::mutex> g(_log->mutex);
            if (c.reader < 0) return;                         // being closed already
            if (!waiting(c)) { c.movedMs = millis(); return; }
            if (millis() - c.movedMs <= GfxLog::WAIT_MS) return;     // takes nothing: the same 10 s
            unread(i);                                        // nobody waits for it any more
        }
        drop(i, "took nothing for too long");
    }

    static bool betweenFrames(const Client &c) { return c.head == 0; }

    // Follow the frames in bytes that are on their way to a client.
    static void follow(Client &c, const uint8_t *d, size_t n)
    {
        while (n) {
            if (c.head < 3) {
                if (c.head == 1) c.headLo = *d;
                if (c.head == 2) c.left = (uint16_t)(c.headLo | (*d << 8));
                c.head++; d++; n--;
            } else {
                const size_t k = n < c.left ? n : c.left;
                c.left -= (uint16_t)k; d += k; n -= k;
            }
            if (c.head == 3 && !c.left) c.head = 0;
        }
    }

    // Frames meant for one client, sent between the others.  Caller holds _sending.
    void sendPing(Client &c)
    {
        const bool ping = c.pingDue;
        sendOwn(c, c.pingDue, GFX_CMD_PING);
        if (ping && !c.pingDue && _onPingSent) _onPingSent();
        sendOwn(c, c.askDue, GFX_CMD_VERSION_QUERY);
    }
    void sendOwn(Client &c, bool &due, uint8_t cmd)
    {
        const uint8_t frame[] = {0xA5, 0x01, 0x00, cmd};
        if (!c.used || !due || !betweenFrames(c) || !gfxRoomFor(sizeof(frame), SEND_RESERVE) || !_link.ready(c.id)) return;
        _link.write(c.id, frame, sizeof(frame));
        due = false;
    }

    // Give up a client's place and whatever it held.
    void forget(int i)
    {
        const GfxInputOwner::Result r = _input.release(i);
        {
            std::lock_guard<std::mutex> g(_log->mutex);
            unread(i);
            _c[i].used = false;
            _c[i].visible = false;
            _count = _count - 1;
        }
        lift(r);                                                        // its finger
    }

    int find(uint32_t id) const
    {
        for (int i = 0; i < MAX; i++) if (_c[i].used && _c[i].id == id) return i;
        return -1;
    }

    bool shownByOthers(int i) const
    {
        for (int k = 0; k < MAX; k++) if (k != i && _c[k].used && _c[k].visible) return true;
        return false;
    }

    void lift(const GfxInputOwner::Result &r)
    {
        if (r.lift && _onTouch) _onTouch(BC_CMD_TOUCH_UP, r.liftX, r.liftY, BC_TOUCH_Z_NONE);
    }

    // The sketch hears that the display is available when the first client shows it, not for each
    // one that joins: those are painted from the history, unless it could not paint them.
    void availability(int i, bool on)
    {
        Client &c = _c[i];
        const bool others = shownByOthers(i);
        const bool unpainted = on && c.joining && !c.painted;
        c.visible = on;
        if (on && c.joining) c.askDue = true;      // what this one supports: each is asked itself
        if (on) c.joining = false;
        if (!others && _onAvailable) _onAvailable(on);
        if (unpainted && (others || _log->shownElsewhere(*this) || (_count > 1 && !_onAvailable))) repaintAll();
    }

    // The history could not paint a newcomer: ask the sketch to draw again, for everyone.
    void repaintAll()
    {
        Serial.printf("%s no history for the new client: asking the sketch to repaint\n", _tag);
        _linkEpoch = _linkEpoch + 1;                          // fonts too
        if (_log->repaint)   _log->repaint();                 // shared: the owner tells the sketch
        else if (_onAvailable) _onAvailable(true);
        else if (_onRedraw)  _onRedraw();
        else if (_onConnected) _onConnected();
    }

    // A new client: first the settings and everything since the last clear screen (when that is
    // still in the buffer), then the frames sent from now on.  Caller holds the log's mutex.
    void paint(int i)
    {
        Client &c = _c[i];
        c.join.clear();
        c.joinAt = 0;
        c.painted = false;
        if (_log->ring.hasHistory()) {
            const size_t history = _log->ring.historySize(), need = _log->history.preludeBound() + history;
            if (gfxRoomFor(need)) {
                c.join.reserve(need);
                _log->history.prelude(c.join);
                size_t to = c.join.size();
                c.join.resize(to + history);
                _log->ring.copyHistory(c.join.data() + to);
                for (size_t at = to, end = c.join.size(); at + 4 <= end;) {   // the history is whole frames
                    const size_t n = 3 + (c.join[at + 1] | (c.join[at + 2] << 8));
                    if (at + n > end) break;
                    if (GfxHistory::replayable(GfxHistory::command(&c.join[at], n))) {
                        memmove(&c.join[to], &c.join[at], n);
                        to += n;
                    }
                    at += n;
                }
                c.join.resize(to);
                // A font the history only asked about is in the first client's cache, maybe not in others'.
                c.painted = _log->ring.readers() == 0 || _log->history.fontsComplete();
            } else {
                Serial.printf("%s not enough memory to paint from the history (%u bytes)\n", _tag, (unsigned)need);
            }
        }
        c.reader = _log->ring.addReader();
    }

    // Stop buffering for a client.  Caller holds the log's mutex.
    void unread(int i)
    {
        _log->ring.removeReader(_c[i].reader);
        _c[i].reader = -1;
        std::vector<uint8_t>().swap(_c[i].join);
        _c[i].joinAt = 0;
    }

    // GfxLog::User
    bool showing() const override
    {
        for (const Client &c : _c) if (c.used && c.visible) return true;
        return false;
    }
    void markFlush() override
    {
        std::lock_guard<std::mutex> g(_log->mutex);
        for (int i = 0; i < MAX; i++) {
            const bool there = _c[i].used && _c[i].reader >= 0;
            _flushWho[i]   = there ? _c[i].serial : 0;
            _flushUntil[i] = there ? _c[i].taken + (uint32_t)waiting(_c[i]) : 0;
        }
    }
    Flush pushFlush() override
    {
        drain();
        std::lock_guard<std::mutex> g(_log->mutex);
        Flush f = NOBODY;
        for (int i = 0; i < MAX; i++) {
            const Client &c = _c[i];
            if (!_flushWho[i] || !c.used || c.serial != _flushWho[i] || c.reader < 0) continue;
            if (((int32_t)(c.taken - _flushUntil[i]) >= 0 || !waiting(c)) && !c.reqLen) return DONE;   // (or cleared)
            f = BEHIND;
        }
        return f;
    }
    // ...the buffer is full, or has been emptied.
    void giveUpBehind(size_t len) override
    {
        for (int i = 0; i < MAX; i++)
            if (_c[i].used && _c[i].reader >= 0 && _log->ring.pending(_c[i].reader) + len > _log->ring.capacity()) {
                _slow[_nSlow++] = _c[i].id;
                unread(i);
            }
    }
    void closeGivenUp() override
    {
        for (int k = 0; k < _nSlow; k++) {
            Serial.printf("%s Dropping a client: tx stalled\n", _tag);
            _link.close(_slow[k]);
        }
        _nSlow = 0;
    }
    void cleared() override
    {
        for (int i = 0; i < MAX; i++) { _c[i].join.clear(); _c[i].joinAt = 0; _c[i].head = 0; _c[i].reqLen = 0; }
    }

    // A read request: not for the shared buffer.  Hand it to the one client that is to answer,
    // to go out after everything drawn so far.
    void request(const uint8_t *data, uint16_t len)
    {
        std::lock_guard<std::mutex> g(_log->mutex);
        for (Client &c : _c) c.reqLen = 0;          // only one is ever outstanding
        if (_target) _reader = _target;
        else pickReader();
        for (Client &c : _c) {
            if (!c.used || c.serial != _reader || c.reader < 0) continue;
            memcpy(c.req, data, len);
            c.reqLen = len;
            c.reqAfter = c.join.size() - c.joinAt + _log->ring.pending(c.reader);
        }
    }

    // The longest connected client that is showing the picture, or failing that the longest
    // connected.  Caller holds the log's mutex.
    void pickReader()
    {
        const Client *best = nullptr;
        for (const Client &c : _c) {
            if (!c.used) continue;
            if (!best || (c.visible && !best->visible) || (c.visible == best->visible && c.serial < best->serial)) best = &c;
        }
        _reader = best ? best->serial : 0;
    }

    void drop(int i, const char *why)
    {
        if (!_c[i].used) return;
        Serial.printf("%s Dropping a client: %s\n", _tag, why);
        _link.close(_c[i].id);
    }

    bool lockSend()                       // wait a little for another thread's drain or ping
    {
        for (int ms = 0; ms < 20; ms++) {
            if (_sending.try_lock()) return true;
            delay(1);
        }
        return _sending.try_lock();
    }

    // Sent past the buffer, so that pings do not fill up the history.
    void ping()
    {
        if (!lockSend()) return;
        std::lock_guard<std::mutex> s(_sending, std::adopt_lock);
        for (int i = 0; i < MAX; i++) { _c[i].pingDue = _c[i].used; sendPing(_c[i]); }
    }

    GfxClientLink  &_link;
    uint8_t         _out[CHUNK];  // the piece being sent (guarded by _sending)
    const char     *_tag;
    bool            _begun = false;
    std::mutex      _sending;     // read + write must be atomic or chunks reorder
    std::shared_ptr<GfxLog> _log = std::make_shared<GfxLog>();   // its mutex also protects the clients' places
    uint32_t        _slow[MAX];   // clients being closed for leaving no room
    int             _nSlow = 0;
    Client          _c[MAX];
    volatile int      _count = 0;
    volatile uint32_t _linkEpoch = 0;
    volatile uint32_t _reader = 0;         // id of the client that answers readback
    volatile uint32_t _target = 0;         // the one asked for, 0 = pick
    uint32_t          _lastPingMs = 0, _pingMs = PING_MS, _deadMs = DEAD_MS;
    std::function<void()>                                   _onPingSent, _onPong;
    uint32_t          _flushWho[MAX] = {}, _flushUntil[MAX] = {};   // flushWait(): who, and how far
    GfxInputOwner     _input;
    mutable Stats     _stats;
    std::function<void()>                                   _onConnected, _onDisconnected, _onRedraw;
    std::function<void(uint8_t, int16_t, int16_t, uint8_t)> _onTouch;
    std::function<void(uint8_t)>                            _onKey;
    std::function<void(bool)>                               _onAvailable;
    std::function<void(uint8_t, uint8_t, uint32_t)>         _onVersion;
    GraphicsTransport::FontReplyFn                          _onFont;
    GraphicsTransport::PixelReplyFn                         _onPixel;
};

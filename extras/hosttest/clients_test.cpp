// GfxClients with fake clients: join paint, backpressure, a slow one, a full house, input.
#include <GfxClients.h>
#include <algorithm>
#include <cstdio>
#include <map>
#include <vector>

HostSerial Serial;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)

struct Peer {
    int queries = 0;
    std::vector<uint8_t> got;
    size_t largest = 0;
    bool open = true, ready = true, failSend = false;
};
struct FakeLink : GfxClientLink {
    std::map<uint32_t, Peer> peer;
    bool ready(uint32_t id) override { return peer[id].open && peer[id].ready; }
    bool write(uint32_t id, const uint8_t *d, size_t n) override
    {
        if (peer[id].failSend) return false;
        if (n > peer[id].largest) peer[id].largest = n;
        // The version query is each client's own, not part of the picture: counted apart.
        if (n == 4 && d[0] == 0xA5 && d[1] == 1 && !d[2] && d[3] == GFX_CMD_VERSION_QUERY) { peer[id].queries++; return true; }
        peer[id].got.insert(peer[id].got.end(), d, d + n);
        return true;
    }
    void close(uint32_t id) override { peer[id].open = false; }
};

static std::vector<uint8_t> cmd(uint8_t op, std::vector<uint8_t> p)
{
    std::vector<uint8_t> f = {0xA5, (uint8_t)((p.size() + 1) & 255), (uint8_t)((p.size() + 1) >> 8), op};
    f.insert(f.end(), p.begin(), p.end());
    return f;
}
static std::vector<uint8_t> join(std::vector<uint8_t> a, const std::vector<uint8_t> &b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
static void send(GfxClients &t, const std::vector<uint8_t> &f) { t.send(f.data(), (uint16_t)f.size()); }

// What a client sends back.
static void say(GfxClients &t, uint32_t id, uint8_t op, std::vector<uint8_t> p)
{
    std::vector<uint8_t> f = {BC_MAGIC, (uint8_t)(p.size() + 1), 0, op};
    f.insert(f.end(), p.begin(), p.end());
    t.receive(id, f.data(), f.size());
}

// A client that is behind has part of a frame: the ping must wait for the end of it.
static void pingBetweenFrames()
{
    struct Slow : GfxClientLink {                    // busy after each full piece, until freed
        std::vector<uint8_t> got;
        bool free = true;
        bool ready(uint32_t) override { return free; }
        bool write(uint32_t, const uint8_t *d, size_t n) override
        {
            got.insert(got.end(), d, d + n);
            if (n >= GfxClients::CHUNK) free = false;
            return true;
        }
        void close(uint32_t) override {}
    } link;
    GfxClients t(link, "[Test]");
    CHECK(t.begin(16384) && t.add(1));
    const auto f = cmd(GFX_CMD_DRAW_PIXEL, std::vector<uint8_t>(996, 7));
    std::vector<uint8_t> sent;
    for (int i = 0; i < 5; i++) { send(t, f); sent.insert(sent.end(), f.begin(), f.end()); }
    t.drain();                                       // one piece: it ends inside the third frame
    delay(GfxClients::PING_MS + 10);
    link.free = true;
    t.service();                                     // ping due while the rest waits
    for (int i = 0; i < 5; i++) { link.free = true; t.drain(); }
    const std::vector<uint8_t> ping = {0xA5, 1, 0, GFX_CMD_PING};
    auto at = std::search(link.got.begin(), link.got.end(), ping.begin(), ping.end());
    CHECK(at != link.got.end() && (at - link.got.begin()) % f.size() == 0);
    if (at != link.got.end()) link.got.erase(at, at + 4);
    CHECK(link.got == sent);
}

// Every client is asked what it supports when it first shows the picture, and only that one.
static void eachIsAsked()
{
    FakeLink link;
    GfxClients t(link, "[Test]");
    CHECK(t.begin(16384) && t.add(1) && t.add(2));
    t.drain();
    CHECK(!link.peer[1].queries && !link.peer[2].queries);
    say(t, 1, BC_CMD_DISPLAY_AVAILABLE, {1});
    t.drain();
    CHECK(link.peer[1].queries == 1 && !link.peer[2].queries);
    say(t, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    say(t, 1, BC_CMD_DISPLAY_AVAILABLE, {0});
    say(t, 1, BC_CMD_DISPLAY_AVAILABLE, {1});          // back in front: it is known already
    t.drain();
    CHECK(link.peer[1].queries == 1 && link.peer[2].queries == 1);
    say(t, 2, BC_CMD_VERSION, {1, 0, 0, 0, 0x3F, 0x03, 0, 0});
    GfxDisplayInfo d[4];
    CHECK(t.displays(d, 4, GfxDisplayType::Web) == 2 && d[1].caps == 0x33F && d[0].caps == GFX_CAPS_UNKNOWN);
}

// Two sets of clients on one buffer: written once, both painted from one history, and the
// writer drops a client of the other set that leaves no room.
static void sharedLog()
{
    FakeLink web, app;
    auto log = std::make_shared<GfxLog>();
    GfxClients a(web, "[Web]"), b(app, "[App]");
    CHECK(a.share(log) && b.share(log));
    CHECK(a.begin(16384) && b.begin(4096) && b.capacity() == 16384);
    CHECK(!a.share(std::make_shared<GfxLog>()));         // too late once begun
    const auto clear = cmd(GFX_CMD_FILL_SCREEN, {0, 0}), dot = cmd(GFX_CMD_DRAW_PIXEL, {1, 0, 1, 0, 0, 0});
    CHECK(a.add(1));
    send(a, clear);
    send(a, dot);                                        // one set writes, for both
    CHECK(b.add(7));
    a.drain();
    b.drain();
    CHECK(web.peer[1].got == join(clear, dot));
    const auto &late = app.peer[7].got;                  // settings, then the same two frames
    CHECK(late.size() >= clear.size() + dot.size() &&
          std::equal(dot.begin(), dot.end(), late.end() - dot.size()));

    CHECK(a.add(2) && a.add(3) && a.add(4) && b.add(8) && b.add(9) && b.add(10) && !b.add(11));
    CHECK(log->ring.readers() == 8);
    app.peer[7].ready = false;                           // never reads again
    const auto big = cmd(GFX_CMD_DRAW_PIXEL, std::vector<uint8_t>(3000, 7));
    for (int i = 0; i < 5; i++) { send(a, big); a.drain(); b.drain(); }
    hostSkipMs += GfxClients::WAIT_MS - 100;
    send(a, big);                                        // waits, then drops the one in the other set
    CHECK(!app.peer[7].open && app.peer[8].open && web.peer[1].open);
}

// Readback: one client answers, the longest connected of those showing.
static void oneAnswersReadback()
{
    FakeLink link;
    GfxClients t(link, "[Test]");
    std::vector<uint8_t> from;
    t.onPixelReply([&](uint8_t, uint8_t, const uint8_t *p, size_t) { from.push_back(p[0]); });
    CHECK(t.begin(16384) && t.add(1) && t.add(2) && t.add(3));
    const auto read = cmd(GFX_CMD_READ_CHECKSUM, {1, 0, 0, 0, 0, 8, 0, 8, 0});
    auto ask = [&] { from.clear(); send(t, read); for (uint8_t id = 1; id <= 4; id++) say(t, id, BC_CMD_PIXEL_CHECKSUM, {id, 0, 0, 0, 0, 0}); };
    ask();
    CHECK(from == std::vector<uint8_t>{1});              // none has said it is showing: the oldest
    say(t, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    say(t, 3, BC_CMD_DISPLAY_AVAILABLE, {1});
    ask();
    CHECK(from == std::vector<uint8_t>{2});              // the oldest that is showing
    const uint32_t two = t.readerId();
    t.remove(2);
    CHECK(t.add(4));                                     // takes the freed place, but is the newest
    say(t, 4, BC_CMD_DISPLAY_AVAILABLE, {1});
    ask();
    CHECK(from == std::vector<uint8_t>{3} && t.readerId() != two);
}

// A read request reaches the chosen client alone, after what was drawn before it.
static void requestGoesToOne()
{
    FakeLink link;
    GfxClients t(link, "[Test]");
    CHECK(t.begin(16384) && t.add(1, "10.0.0.5") && t.add(2, "10.0.0.5") && t.add(3, "10.0.0.9"));
    GfxDisplayInfo d[4];
    CHECK(t.displays(d, 4, GfxDisplayType::Web) == 3);
    CHECK(d[0].number == 1 && d[1].number == 2 && d[2].number == 1 && d[0].id < d[1].id && !strcmp(d[2].name, "10.0.0.9"));
    link.peer.clear();
    const auto dot = cmd(GFX_CMD_DRAW_PIXEL, std::vector<uint8_t>(996, 7)),
               read = cmd(GFX_CMD_READ_CHECKSUM, {1, 0, 0, 0, 0, 8, 0, 8, 0});
    std::vector<uint8_t> drawn;
    for (int i = 0; i < 5; i++) { send(t, dot); drawn = join(drawn, dot); }
    t.setReader(d[1].id);
    send(t, read);                                       // the backlog is more than one piece
    send(t, dot);
    t.drain();
    CHECK(link.peer[1].got == join(drawn, dot) && link.peer[3].got == join(drawn, dot));
    CHECK(link.peer[2].got == join(join(drawn, read), dot));
    CHECK(t.readerId() == d[1].id);
    t.remove(2);
    link.peer.clear();
    send(t, read);                                       // the chosen one has gone: nobody gets it
    t.drain();
    CHECK(link.peer[1].got.empty() && link.peer[3].got.empty());
    CHECK(t.add(4, "10.0.0.5") && t.displays(d, 4, GfxDisplayType::Web) == 3);
    int two = 0;
    for (int i = 0; i < 3; i++) two += !strcmp(d[i].name, "10.0.0.5") && d[i].number == 2;
    CHECK(two == 1);                                     // the freed number is used again
}

int main()
{
    Serial.quiet = true;
    FakeLink link;
    GfxClients t(link, "[Test]");
    int joins = 0, leaves = 0, redraws = 0, keys = 0;
    std::vector<int> shown, touches, have;
    t.onConnected([&] { joins++; });
    t.onDisconnected([&] { leaves++; });
    t.onRedrawRequest([&] { redraws++; });
    t.onDisplayAvailable([&](bool on) { shown.push_back(on); });
    t.onKey([&](uint8_t) { keys++; });
    t.onTouch([&](uint8_t c, int16_t, int16_t, uint8_t) { touches.push_back(c); });
    t.onFontReply([&](uint8_t, const uint8_t *p, size_t) { have.push_back(p[1]); });
    CHECK(t.begin(24576));
    const auto clear = cmd(GFX_CMD_FILL_SCREEN, {0, 0}), dot = cmd(GFX_CMD_DRAW_PIXEL, {1, 0, 1, 0, 9, 9}),
               big = cmd(GFX_CMD_DRAW_PIXEL, std::vector<uint8_t>(996, 7));
    const std::vector<uint8_t> at = {5, 0, 6, 0, 128};
    Peer &a = link.peer[1], &b = link.peer[2], &c = link.peer[3], &d = link.peer[4], &e = link.peer[5];

    CHECK(!t.connected() && t.txSpace() == 0);
    CHECK(t.add(1));
    say(t, 1, BC_CMD_DISPLAY_AVAILABLE, {1});
    CHECK(joins == 1 && shown == std::vector<int>{1});
    say(t, 1, BC_CMD_FONT_HAVE, {7, 3});                // one client: its answer goes through
    send(t, clear);
    send(t, dot);
    t.drain();
    a.got.clear();

    CHECK(t.add(2));                                    // painted alone; the others and the sketch hear nothing
    say(t, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    t.drain();
    CHECK(t.count() == 2 && a.open && b.open);
    CHECK(a.got.empty() && !b.got.empty());
    CHECK(joins == 1 && shown.size() == 1 && redraws == 0);
    say(t, 1, BC_CMD_FONT_HAVE, {8, 3});                // several: fonts must be sent
    CHECK((have == std::vector<int>{3, 0}));

    b.got.clear();
    send(t, dot);                                       // both get what is drawn from now on
    t.drain();
    CHECK(a.got == dot && b.got == dot);

    say(t, 1, BC_CMD_KEY1, {});                         // 1 has the input; 2 waits until 1 is idle
    say(t, 2, BC_CMD_KEY1, {});
    say(t, 2, BC_CMD_TOUCH_DOWN, at);
    CHECK(keys == 1 && touches.empty());
    hostSkipMs += 2000;
    say(t, 2, BC_CMD_TOUCH_DOWN, at);
    say(t, 1, BC_CMD_KEY1, {});
    CHECK(keys == 1 && (touches == std::vector<int>{BC_CMD_TOUCH_DOWN}));
    hostSkipMs += 9000;                                 // a finger held still keeps the input
    say(t, 1, BC_CMD_KEY1, {});
    CHECK(keys == 1);

    say(t, 2, BC_CMD_DISPLAY_AVAILABLE, {0});           // one hidden: still shown elsewhere
    say(t, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    say(t, 2, BC_CMD_REDRAW_REQUEST, {});
    CHECK(shown.size() == 1 && redraws == 0);

    CHECK(t.add(3) && t.add(4));
    CHECK(!t.add(5) && t.count() == 4);                 // no place left, nobody else disturbed
    CHECK(a.open && b.open && c.open && d.open && e.open);
    CHECK(!t.remove(5) && t.count() == 4 && leaves == 0);

    CHECK(t.remove(2));                                 // its finger is lifted
    CHECK((touches == std::vector<int>{BC_CMD_TOUCH_DOWN, BC_CMD_TOUCH_UP}) && leaves == 0);
    t.remove(3);
    t.remove(4);

    b = Peer();                                         // a client that stops reading is dropped, the other carries on
    t.add(2);
    t.drain();
    a.got.clear();
    b.ready = false;
    for (int i = 0; i < 24; i++) { send(t, big); t.drain(); }   // the buffer is now nearly full for 2
    hostSkipMs += GfxClients::WAIT_MS - 100;
    for (int i = 0; i < 16; i++) { send(t, big); t.drain(); }
    CHECK(!b.open && a.open && a.got.size() == 40u * big.size());
    t.remove(2);

    b = Peer();                                         // closeSlowest(): only the one furthest behind
    t.add(2);
    t.drain();
    b.ready = false;
    send(t, big);
    t.drain();
    t.closeSlowest("test");
    CHECK(!b.open && a.open);
    t.remove(2);

    a.failSend = true;                                  // bytes lost: close it, it reconnects
    send(t, dot);
    t.drain();
    CHECK(!a.open);
    a = Peer();
    t.remove(1);
    t.add(1);

    say(t, 1, BC_CMD_DISPLAY_AVAILABLE, {1});
    t.clear();
    for (int i = 0; i < 30; i++) { send(t, big); t.drain(); }   // more than the buffer holds: no history
    shown.clear();
    b = Peer();
    t.add(2);
    const uint32_t epoch = t.linkEpoch();
    say(t, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    t.drain();
    CHECK(b.got.empty() && shown == std::vector<int>{1} && t.linkEpoch() == epoch + 1);

    shown.clear();
    say(t, 1, BC_CMD_DISPLAY_AVAILABLE, {0});
    CHECK(shown.empty());
    say(t, 2, BC_CMD_DISPLAY_AVAILABLE, {0});           // the last one hidden
    CHECK(shown == std::vector<int>{0});
    t.remove(1);
    t.remove(2);
    CHECK(leaves == 2 && t.count() == 0 && !t.connected());    // twice: client 1 left alone once above

    // A client that joins late gets the settings and everything since the last clear screen.
    FakeLink link2;
    GfxClients u(link2, "[Test]");
    u.begin(24576);
    const auto begin = cmd(GFX_CMD_BEGIN, {64, 0, 32, 0}), before = cmd(GFX_CMD_DRAW_PIXEL, {1, 0, 1, 0, 9, 9}),
               after = cmd(GFX_CMD_DRAW_PIXEL, {2, 0, 2, 0, 9, 9}), ask = cmd(GFX_CMD_VERSION_QUERY, {});
    send(u, begin);                                     // nobody connected: recorded
    send(u, before);
    send(u, clear);
    send(u, ask);
    send(u, after);
    u.add(1);
    u.drain();
    const std::vector<uint8_t> &got = link2.peer[1].got, want = join(clear, after);
    auto has = [&](const std::vector<uint8_t> &f) { return std::search(got.begin(), got.end(), f.begin(), f.end()) != got.end(); };
    CHECK(has(begin) && has(want) && !has(before) && !has(ask));

    int repaints = 0;                                   // a font the history only asked about is kept by
    u.onDisplayAvailable([&](bool on) { repaints += on; });   // the first client, not surely by the next
    say(u, 1, BC_CMD_DISPLAY_AVAILABLE, {1});
    send(u, clear);
    send(u, cmd(GFX_CMD_FONT_QUERY, {1, 1, 1, 0x11, 0x22, 0x33, 0x44}));
    u.add(2);
    say(u, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    CHECK(repaints == 2);
    u.remove(2);

    Peer &p = link2.peer[1];                            // pings, and a client gone silent
    const std::vector<uint8_t> ping = cmd(GFX_CMD_PING, {});
    u.drain();
    hostSkipMs += GfxClients::PING_MS;
    p.got.clear();
    u.service();
    CHECK(p.open && p.got == ping);
    hostSkipMs += GfxClients::DEAD_MS;
    u.service();
    CHECK(!p.open);

    FakeLink link3;                                     // short of memory: a smaller buffer, and a
    GfxClients s(link3, "[Test]");                      // newcomer is left to the sketch
    gfxMemoryLimit() = 7000;
    CHECK(s.begin(24576) && s.capacity() == 6144);
    send(s, clear);
    send(s, dot);
    for (int i = 0; i < 5; i++) send(s, big);
    int asked = 0;
    s.onDisplayAvailable([&](bool on) { asked += on; });
    gfxMemoryLimit() = 4096;                            // room for a client, not for 5 KB of history
    s.add(1);
    say(s, 1, BC_CMD_DISPLAY_AVAILABLE, {1});
    s.drain();
    CHECK(link3.peer[1].got.empty());
    CHECK(s.add(2));
    s.remove(2);
    CHECK(s.add(2));
    say(s, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    s.drain();
    CHECK(link3.peer[2].got.empty() && asked == 2);
    send(s, dot);
    s.drain();
    CHECK(link3.peer[2].got == dot);
    gfxMemoryLimit() = 3000;                            // too little for another client
    CHECK(!s.add(3) && s.count() == 2);
    gfxMemoryLimit() = 100;                             // too little to send: it waits, nothing is lost
    link3.peer[2].got.clear();
    send(s, big);
    s.drain();
    CHECK(link3.peer[2].got.empty());
    gfxMemoryLimit() = SIZE_MAX;
    s.drain();
    CHECK(link3.peer[2].got == big);
    s.clear();
    send(s, clear);
    for (int i = 0; i < 5; i++) send(s, big);            // a paint and a backlog, in pieces
    s.add(3);
    s.drain();
    CHECK(link3.peer[3].got.size() >= 5 * big.size() && link3.peer[3].largest == GfxClients::CHUNK);
    GfxClients tiny(link3, "[Test]");
    CHECK(tiny.begin(10) && tiny.capacity() == GFX_MAX_FRAME_BYTES);

    std::vector<uint8_t> font(16, 0);                   // no memory to keep a font: ask for a repaint
    font[0] = 1; font[1] = 9; font[10] = 10; font[12] = 0xE8; font[13] = 3;    // 10 glyphs, 1000 B
    GfxClients f(link3, "[Test]");
    f.begin(24576);
    int again = 0;
    f.onDisplayAvailable([&](bool on) { again += on; });
    link3.peer.clear();
    f.add(1);
    say(f, 1, BC_CMD_DISPLAY_AVAILABLE, {1});
    send(f, clear);
    gfxMemoryLimit() = 1000;
    send(f, cmd(GFX_CMD_FONT_DEFINE, font));
    std::vector<uint8_t> chunk(5 + 1070, 0);             // all of its data: complete, if it was kept
    chunk[0] = 1;
    send(f, cmd(GFX_CMD_FONT_CHUNK, chunk));
    gfxMemoryLimit() = SIZE_MAX;
    f.add(2);
    say(f, 2, BC_CMD_DISPLAY_AVAILABLE, {1});
    CHECK(again == 2);

    pingBetweenFrames();
    oneAnswersReadback();
    sharedLog();
    eachIsAsked();
    requestGoesToOne();
    printf("%s clients\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

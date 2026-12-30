// MultiTransport with two transports that share its log: each frame written once, a late joiner
// painted without the others being redrawn, a slow one dropped, readback to one of them.
#include <GfxClients.h>
#include <transport/MultiTransport.h>
#include <algorithm>
#include <atomic>
#include <thread>
#include <cstdio>
#include <map>
#include <vector>

HostSerial Serial;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)

using Bytes = std::vector<uint8_t>;

struct Peer {
    Bytes got;
    int queries = 0;
    bool open = true, ready = true;
};

// A transport with several displays, as WebTransport is, moved by hand.
struct Fake : GraphicsTransport, GfxClientLink {
    std::map<uint32_t, Peer> peer;
    GfxClients clients{*this, "[Fake]"};
    int sends = 0;                                   // calls of send()

    bool ready(uint32_t id) override { return peer[id].open && peer[id].ready; }
    bool write(uint32_t id, const uint8_t *d, size_t n) override
    {
        if (n == 4 && d[0] == 0xA5 && d[1] == 1 && !d[2] && d[3] == GFX_CMD_VERSION_QUERY) { peer[id].queries++; return true; }
        peer[id].got.insert(peer[id].got.end(), d, d + n);
        return true;
    }
    void close(uint32_t id) override { peer[id].open = false; }

    bool shareLog(const std::shared_ptr<GfxLog> &log) override { return clients.share(log); }
    void send(const uint8_t *d, uint16_t n) override { sends++; clients.send(d, n); }
    bool canSend() const override { return clients.connected(); }
    bool keepsHistory() const override { return true; }
    void flush() override { clients.drain(); }
    void onConnected(std::function<void()> cb) override { clients.onConnected(cb); }
    void onDisconnected(std::function<void()> cb) override { clients.onDisconnected(cb); }
    void onDisplayAvailable(std::function<void(bool)> cb) override { clients.onDisplayAvailable(cb); }
    void onRedrawRequest(std::function<void()> cb) override { clients.onRedrawRequest(cb); }
    void onVersion(std::function<void(uint8_t, uint8_t, uint32_t)> cb) override { clients.onVersion(cb); }
    void onFontReply(FontReplyFn cb) override { clients.onFontReply(cb); }

    void say(uint32_t id, uint8_t op, Bytes p)       // what a display sends back
    {
        Bytes f = {BC_MAGIC, (uint8_t)(p.size() + 1), 0, op};
        f.insert(f.end(), p.begin(), p.end());
        clients.receive(id, f.data(), f.size());
    }
    bool join(uint32_t id)                           // connects and shows its page
    {
        if (!clients.add(id)) return false;
        say(id, BC_CMD_DISPLAY_AVAILABLE, {1});
        return true;
    }
};

// A transport of the usual kind.
struct Plain : GraphicsTransport {
    Bytes got;
    void send(const uint8_t *d, uint16_t n) override { got.insert(got.end(), d, d + n); }
    bool canSend() const override { return true; }
};

static Bytes cmd(uint8_t op, Bytes p)
{
    Bytes f = {0xA5, (uint8_t)((p.size() + 1) & 255), (uint8_t)((p.size() + 1) >> 8), op};
    f.insert(f.end(), p.begin(), p.end());
    return f;
}
static int count(const Bytes &in, const Bytes &what)
{
    int n = 0;
    for (auto at = in.begin(); (at = std::search(at, in.end(), what.begin(), what.end())) != in.end(); at += what.size()) n++;
    return n;
}

int main()
{
    Serial.quiet = true;
    Fake web, app;
    Plain ble;
    MultiTransport multi;
    CHECK(multi.add(web) && multi.add(app) && multi.add(ble));
    int connects = 0, shows = 0, hides = 0, disconnects = 0;
    multi.onConnected([&] { connects++; });
    multi.onDisconnected([&] { disconnects++; });
    multi.onDisplayAvailable([&](bool on) { on ? shows++ : hides++; });
    CHECK(web.clients.begin(16384) && app.clients.begin(4096) && app.clients.capacity() == 16384);   // one buffer
    CHECK(multi.keepsHistory());

    auto send = [&](const Bytes &f) { multi.send(f.data(), (uint16_t)f.size()); };
    auto drain = [&] { web.clients.drain(); app.clients.drain(); };
    const Bytes clear = cmd(GFX_CMD_FILL_SCREEN, {0, 0}), dot = cmd(GFX_CMD_DRAW_PIXEL, {1, 0, 1, 0, 0, 0}),
                two = cmd(GFX_CMD_DRAW_PIXEL, {2, 0, 2, 0, 0, 0});

    send(clear);                                     // nobody there: recorded all the same
    CHECK(web.join(1));
    CHECK(connects == 1 && shows == 1);
    send(dot);
    drain();
    CHECK(web.sends == 0 && app.sends == 0 && ble.got.size() == clear.size() + dot.size());
    CHECK(count(web.peer[1].got, clear) == 1 && count(web.peer[1].got, dot) == 1);

    // Joins the other transport late: painted from the history, nobody asked to redraw.
    const uint32_t epoch = multi.linkEpoch();
    CHECK(app.join(7));
    drain();
    CHECK(connects == 1 && shows == 1 && multi.linkEpoch() == epoch);
    CHECK(count(app.peer[7].got, clear) == 1 && count(app.peer[7].got, dot) == 1);
    CHECK(multi.availableCount() == 2);              // both (the plain one never said it is showing)

    // One display on each transport is still two displays: a font is not taken as kept.
    int keeps = -1;
    multi.onFontReply([&](uint8_t, const uint8_t *p, size_t n) { if (n == 2) keeps = p[1]; });
    web.say(1, BC_CMD_FONT_HAVE, {3, 1});
    CHECK(keeps == 0);
    send(two);
    drain();
    CHECK(count(web.peer[1].got, two) == 1 && count(app.peer[7].got, two) == 1);   // written once
    CHECK(count(web.peer[1].got, dot) == 1);         // the first one saw no repaint

    // Each display is asked what it supports, once; hidden and back does not lose the answer.
    CHECK(web.peer[1].queries == 1 && app.peer[7].queries == 1);
    web.say(1, BC_CMD_VERSION, {1, 0, 1, 0, 0x3F, 0x03, 0, 0});
    app.say(7, BC_CMD_VERSION, {1, 0, 1, 0, 0x3F, 0x03, 0, 0});
    web.say(1, BC_CMD_DISPLAY_AVAILABLE, {0});
    CHECK(hides == 0);                               // the other still shows
    web.say(1, BC_CMD_DISPLAY_AVAILABLE, {1});
    send(dot);
    drain();
    CHECK(web.peer[1].queries == 1 && multi.caps() == 0x33F && shows == 1);

    // Readback goes to the chosen display alone, after what was drawn before it.
    GfxDisplayInfo d[GFX_MAX_DISPLAYS];
    CHECK(multi.displays(d, GFX_MAX_DISPLAYS) >= 2);
    multi.setReader(d[1].id);                        // the second is the app's
    const Bytes read = cmd(GFX_CMD_READ_CHECKSUM, {1, 0, 0, 0, 0, 8, 0, 8, 0});
    send(read);
    drain();
    CHECK(count(app.peer[7].got, read) == 1 && count(web.peer[1].got, read) == 0 && web.sends == 0 && app.sends == 1);
    multi.setReader(0);

    // flush() waits for the fastest display, on whichever transport: here both stop, then
    // the one on the other transport takes again.
    web.peer[1].ready = app.peer[7].ready = false;
    send(dot);
    std::atomic<bool> freed{false};
    std::thread later([&] { delay(100); freed = true; app.peer[7].ready = true; });
    web.clients.flushWait();
    CHECK(freed);
    later.join();
    web.peer[1].ready = true;
    drain();

    // One stops reading: the sketch waits, then only that one is dropped.
    CHECK(web.join(2));
    app.peer[7].ready = false;
    const Bytes big = cmd(GFX_CMD_DRAW_PIXEL, Bytes(3000, 7));
    for (int i = 0; i < 5; i++) { send(big); drain(); }
    hostSkipMs += GfxLog::WAIT_MS - 100;
    send(big);
    CHECK(!app.peer[7].open && web.peer[1].open && web.peer[2].open && multi.stallDrops() == 0);
    CHECK(app.clients.remove(7));
    CHECK(disconnects == 0 && hides == 0);
    drain();
    CHECK(count(web.peer[1].got, big) == 6 && count(web.peer[2].got, big) >= 1);

    // It comes back with a history that no longer fits: now the sketch is asked to redraw.
    for (int i = 0; i < 8; i++) { send(big); drain(); }
    const int before = shows;
    CHECK(app.join(8));
    CHECK(shows == before + 1 && connects == 1);

    CHECK(web.clients.remove(1) && web.clients.remove(2));
    CHECK(disconnects == 0 && hides == 0);
    CHECK(app.clients.remove(8));
    CHECK(disconnects == 1 && hides == 1);

    printf("%s multi share\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

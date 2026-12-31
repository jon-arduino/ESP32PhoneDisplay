// WiFiTransport against a fake socket: connect, several phones, paint from the history, heartbeat,
// a phone that stops reading, and sharing one buffer with another transport in MultiTransport.
#include <transport/WiFiTransport.h>
#include <transport/MultiTransport.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>

HostSerial Serial;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)

using Bytes = std::vector<uint8_t>;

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
// What a phone sends back.
static void say(AsyncClient *c, uint8_t op, Bytes p)
{
    Bytes f = {BC_MAGIC, (uint8_t)(p.size() + 1), 0, op};
    f.insert(f.end(), p.begin(), p.end());
    c->data(c->dataArg, c, f.data(), f.size());
}
static AsyncClient *connect(Phone &p, uint8_t ip)
{
    AsyncClient *c = hostServer->connect(p, ip);
    say(c, BC_CMD_DISPLAY_AVAILABLE, {1});
    return c;
}

static const Bytes clear_ = cmd(GFX_CMD_FILL_SCREEN, {0, 0}), dot = cmd(GFX_CMD_DRAW_PIXEL, {1, 0, 1, 0, 0, 0}),
                   two = cmd(GFX_CMD_DRAW_PIXEL, {2, 0, 2, 0, 0, 0}), big = cmd(GFX_CMD_DRAW_PIXEL, Bytes(3000, 7)),
                   ping = cmd(GFX_CMD_PING, {});

static void alone()
{
    WiFiTransport wifi("ssid", "pass");
    int connects = 0, disconnects = 0, shows = 0, hides = 0;
    wifi.onConnected([&] { connects++; });
    wifi.onDisconnected([&] { disconnects++; });
    wifi.onDisplayAvailable([&](bool on) { on ? shows++ : hides++; });
    wifi.begin();
    auto send = [&](const Bytes &f) { wifi.send(f.data(), (uint16_t)f.size()); };

    send(clear_);                                        // no phone yet: recorded
    CHECK(!wifi.canSend() && wifi.keepsHistory() && wifi.txSpace() == 0);
    Phone a;
    AsyncClient *ca = connect(a, 5);
    CHECK(wifi.canSend() && connects == 1 && shows == 1 && wifi.replySources() == 1);
    const uint32_t epoch = wifi.linkEpoch();
    a.most = 7;                                          // the socket takes a little at a time,
    a.refuse = 3;                                        // and sometimes nothing
    send(dot);
    wifi.flush();
    CHECK(count(a.got, clear_) == 1 && count(a.got, dot) == 1);
    a.most = 5744;

    GfxDisplayInfo d[2];
    CHECK(wifi.displays(d, 2) == 1 && d[0].type == GfxDisplayType::WiFi && !strcmp(d[0].name, "10.0.0.5") && d[0].visible);

    // Heartbeat: a ping every 3 s, the answer is timed.
    a.got.clear();
    hostSkipMs += 3000;
    hostTaskRound();
    CHECK(count(a.got, ping) == 1);
    hostSkipMs += 40;
    say(ca, BC_CMD_PONG, {});
    CHECK(wifi.rttCount() == 1 && wifi.rttLast() >= 40);

    // A second phone joins: painted from the history, the sketch hears nothing new.
    Phone b, p3, p4, p5;
    AsyncClient *cb = connect(b, 6);
    CHECK(!a.closed && wifi.phoneCount() == 2 && connects == 1 && shows == 1 && wifi.linkEpoch() == epoch);
    hostTaskRound();
    CHECK(count(b.got, clear_) == 1 && count(b.got, dot) == 1);
    send(two);
    wifi.flush();
    CHECK(count(a.got, two) == 1 && count(b.got, two) == 1);
    CHECK(wifi.displays(d, 2) == 2 && !strcmp(d[1].name, "10.0.0.6"));

    // Four places; a fifth phone is refused and the others stay.
    connect(p3, 12);
    connect(p4, 13);
    hostServer->connect(p5, 14);
    CHECK(p5.closed && p5.deleted && wifi.phoneCount() == 4 && !a.closed && !p4.closed);
    CHECK(wifi.bcStats().displayAvailable >= 4);
    wifi.disconnectClient();                             // nobody is behind: all of them
    CHECK(disconnects == 1 && !wifi.canSend());
    disconnects = 0;
    Phone a2;
    AsyncClient *only = connect(a2, 5);
    CHECK(connects == 2);
    (void)cb; (void)ca;

    // Silent for 9 s: dropped.
    hostSkipMs += 9100;
    hostTaskRound();
    CHECK(a2.closed && a2.deleted && disconnects == 1 && !wifi.canSend());
    (void)only;

    // setHeartbeat moves both.
    wifi.setHeartbeat(1000, 2000);
    Phone c;
    connect(c, 7);
    hostSkipMs += 2100;
    hostTaskRound();
    CHECK(c.closed && disconnects == 2);
    wifi.setHeartbeat(3000, 9000);

    // flush() returns only when the frame has been handed to the socket.
    Phone s;
    connect(s, 8);
    wifi.flush();
    s.got.clear();
    s.room = 0;
    send(dot);
    std::atomic<bool> freed{false};
    std::thread later([&] { delay(100); freed = true; s.room = 5744; });
    wifi.flush();
    CHECK(freed && count(s.got, dot) == 1 && !s.closed);
    later.join();

    // ...and a phone that takes nothing for 10 s is dropped, which ends the wait.
    s.room = 0;
    send(dot);
    std::thread skip([&] { delay(100); hostSkipMs += 10100; });
    wifi.flush();
    skip.join();
    CHECK(s.closed && s.deleted && disconnects == 3);

    // Stops reading with the buffer full: the sketch waits for it, then it is dropped.
    Phone e;
    connect(e, 8);
    wifi.flush();
    e.room = 0;
    for (int i = 0; i < 2; i++) send(big);               // the 8 KB buffer holds two
    CHECK(!e.closed);
    hostSkipMs += GfxLog::WAIT_MS - 100;
    send(big);
    CHECK(e.closed && e.deleted && disconnects == 4);

    // dropLink(): gone, and new connections are refused for that long.
    Phone f, g, h;
    connect(f, 9);
    wifi.dropLink(5000);
    CHECK(f.closed && f.deleted && !wifi.canSend());
    hostServer->connect(g, 10);
    CHECK(g.closed && g.deleted && !wifi.canSend());
    hostSkipMs += 5000;
    connect(h, 11);
    CHECK(wifi.canSend() && !h.closed);
    wifi.disconnectClient();
    CHECK(h.closed && h.deleted);

    // ...also when called with no phone there.
    wifi.dropLink(5000);
    Phone i;
    hostServer->connect(i, 12);
    CHECK(i.closed && !wifi.canSend());
    wifi.dropLink();                                     // 0 ends the hold-off
    Phone j;
    connect(j, 12);
    CHECK(wifi.canSend());
    wifi.disconnectClient();
}

// The radio sleeps only while no phone is there, unless the sketch says otherwise.
static void powerSave()
{
    WiFiTransport wifi("ssid", "pass");
    wifi.begin();
    CHECK(WiFiClass::sleeping);
    Phone a, b;
    AsyncClient *ca = connect(a, 5);
    CHECK(!WiFiClass::sleeping);
    AsyncClient *cb = connect(b, 6);
    ca->close();
    CHECK(wifi.phoneCount() == 1 && !WiFiClass::sleeping);
    wifi.setPowerSaveWhileConnected(true);
    CHECK(WiFiClass::sleeping);
    wifi.setPowerSaveWhileConnected(false);
    cb->close();
    CHECK(!wifi.canSend() && WiFiClass::sleeping);
    wifi.setPowerSave(false);
    CHECK(!WiFiClass::sleeping);
}

// A second transport on the shared buffer, as the web one is.
struct Other : GraphicsTransport, GfxClientLink {
    std::map<uint32_t, Bytes> got;
    GfxClients clients{*this, "[Other]"};
    bool ready(uint32_t) override { return true; }
    bool write(uint32_t id, const uint8_t *d, size_t n) override { got[id].insert(got[id].end(), d, d + n); return true; }
    void close(uint32_t) override {}
    bool shareLog(const std::shared_ptr<GfxLog> &log) override { return clients.share(log); }
    void send(const uint8_t *d, uint16_t n) override { clients.send(d, n); }
    bool canSend() const override { return clients.connected(); }
    bool keepsHistory() const override { return true; }
    void onConnected(std::function<void()> cb) override { clients.onConnected(cb); }
    void onDisconnected(std::function<void()> cb) override { clients.onDisconnected(cb); }
    void onDisplayAvailable(std::function<void(bool)> cb) override { clients.onDisplayAvailable(cb); }
};

static void sharing()
{
    Other web;
    WiFiTransport wifi("ssid", "pass");
    MultiTransport multi;
    CHECK(multi.add(web) && multi.add(wifi));
    int connects = 0, shows = 0, disconnects = 0;
    multi.onConnected([&] { connects++; });
    multi.onDisconnected([&] { disconnects++; });
    multi.onDisplayAvailable([&](bool on) { shows += on; });
    web.clients.begin(8192);
    wifi.begin();
    auto send = [&](const Bytes &f) { multi.send(f.data(), (uint16_t)f.size()); };

    CHECK(web.clients.add(1));
    web.clients.receive(1, cmd(0, {}).data(), 0);        // (nothing)
    Bytes on = {BC_MAGIC, 2, 0, BC_CMD_DISPLAY_AVAILABLE, 1};
    web.clients.receive(1, on.data(), on.size());
    send(clear_);
    send(dot);
    web.clients.drain();
    CHECK(connects == 1 && shows == 1 && count(web.got[1], dot) == 1);

    Phone a, b;
    connect(a, 5);                                       // joins late: nobody redraws
    hostTaskRound();
    CHECK(connects == 1 && shows == 1);
    CHECK(count(a.got, clear_) == 1 && count(a.got, dot) == 1);
    send(two);
    web.clients.drain();
    hostTaskRound();
    CHECK(count(a.got, two) == 1 && count(web.got[1], two) == 1);   // written once

    connect(b, 6);                                       // a second phone, same rules
    hostTaskRound();
    CHECK(!a.closed && connects == 1 && shows == 1 && disconnects == 0);
    CHECK(count(b.got, dot) == 1 && count(b.got, two) == 1 && count(web.got[1], two) == 1);

    wifi.dropLink();
    CHECK(a.closed && b.closed && disconnects == 0 && multi.availableCount() == 1);
    web.clients.remove(1);
    CHECK(disconnects == 1);
}

int main()
{
    Serial.quiet = true;
    alone();
    powerSave();
    sharing();
    printf("%s wifi transport\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

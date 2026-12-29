// MultiTransport: which display has touch and keys.
#include <transport/MultiTransport.h>
#include <cstdio>
#include <vector>

HostSerial Serial;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)

struct Fake : GraphicsTransport {
    std::function<void()> connected, disconnected;
    std::function<void(uint8_t)> key;
    std::function<void(uint8_t, int16_t, int16_t, uint8_t)> touch;
    void send(const uint8_t *, uint16_t) override {}
    bool canSend() const override { return true; }
    void onConnected(std::function<void()> cb) override { connected = cb; }
    void onDisconnected(std::function<void()> cb) override { disconnected = cb; }
    void onKey(std::function<void(uint8_t)> cb) override { key = cb; }
    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) override { touch = cb; }
};

int main()
{
    Serial.quiet = true;
    Fake a, b;
    MultiTransport m;
    m.add(a);
    m.add(b);
    std::vector<int> got;       // touch commands, keys as 100+key
    int16_t x = 0;
    m.onTouch([&](uint8_t c, int16_t px, int16_t, uint8_t) { got.push_back(c); x = px; });
    m.onKey([&](uint8_t k) { got.push_back(100 + k); });
    a.connected();
    b.connected();
    const std::vector<int> none;
    auto take = [&] { std::vector<int> r = got; got.clear(); return r; };
    const uint8_t DOWN = BC_CMD_TOUCH_DOWN, MOVE = BC_CMD_TOUCH_MOVE, UP = BC_CMD_TOUCH_UP;

    CHECK(m.inputOwner() == -1);
    a.key(1);
    b.key(2);
    b.touch(DOWN, 1, 1, 128);
    CHECK((take() == std::vector<int>{101}) && m.inputOwner() == 0 && m.inputDiscarded() == 2);
    hostSkipMs += 1900;
    b.key(2);
    CHECK(take() == none);
    hostSkipMs += 100;
    CHECK(m.inputOwner() == -1);
    b.touch(DOWN, 7, 1, 128);                       // idle long enough: b takes over
    CHECK((take() == std::vector<int>{DOWN}) && m.inputOwner() == 1);

    hostSkipMs += 9000;                             // a finger held still keeps the input
    a.key(1);
    CHECK(take() == none);
    hostSkipMs += 1000;                             // ...until it counts as lost: the stroke is ended
    a.key(1);
    CHECK((take() == std::vector<int>{UP, 101}) && x == 7 && m.inputOwner() == 0);

    a.touch(DOWN, 3, 4, 128);                       // the owner's own long stroke is not broken
    hostSkipMs += 10000;
    a.touch(MOVE, 5, 4, 128);
    a.touch(UP, 5, 4, 0);
    CHECK((take() == std::vector<int>{DOWN, MOVE, UP}));

    a.touch(DOWN, 9, 4, 128);                       // the owner leaves with a finger down
    a.disconnected();
    CHECK((take() == std::vector<int>{DOWN, UP}) && x == 9 && m.inputOwner() == -1);
    b.key(2);                                       // free at once
    CHECK((take() == std::vector<int>{102}) && m.inputOwner() == 1);

    a.connected();
    m.setInputIdleMs(0);                            // rule off: everything passes
    a.key(1);
    b.key(2);
    CHECK((take() == std::vector<int>{101, 102}));
    a.touch(DOWN, 1, 1, 128);                       // two fingers at once: nothing is cut
    b.touch(DOWN, 2, 2, 128);
    a.touch(MOVE, 3, 3, 128);
    CHECK((take() == std::vector<int>{DOWN, DOWN, MOVE}));

    printf("%s multi input\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

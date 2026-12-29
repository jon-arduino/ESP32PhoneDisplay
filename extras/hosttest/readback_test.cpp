// Host test for pixel readback (readChecksum, readPixels) and screen capture (captureScreen,
// captureCanvas).
//
// A FakePhone stands in for the RemoteGFX app: it keeps its picture in a GFXcanvas16 (the test
// draws into it directly, as if the app had drawn the commands), follows begin() and
// setRotation(), and answers READ_CHECKSUM / READ_PIXELS on the back channel from another thread,
// in frames of up to GFX_READBACK_CHUNK_PIXELS pixels, the way the app does over BLE.
//
// The capture tests also write build/captures.txt and the expected pixels, which the Makefile
// hands to extras/tools/capture2png.py and check_png.py, so the whole path to a PNG is tested.
//
// Build and run: see Makefile (make test).

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include "ESP32PhoneDisplay.h"
#include "transport/MultiTransport.h"
#include <vector>
#include <string>
#include <thread>
#include <atomic>

HostSerial Serial;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// A Print that keeps what is written, for checking the capture text.
class StringPrint : public Print
{
public:
    std::string s;
    size_t write(uint8_t c) override { s.push_back((char)c); return 1; }
    size_t write(const uint8_t *b, size_t n) override { s.append((const char *)b, n); return n; }
};

static std::vector<std::string> linesOf(const std::string &s)
{
    std::vector<std::string> v;
    size_t a = 0;
    while (a < s.size()) {
        size_t b = s.find('\n', a);
        if (b == std::string::npos) b = s.size();
        v.push_back(s.substr(a, b - a));
        a = b + 1;
    }
    return v;
}

// ─────────────────────────────────────────────────────────────────────────────
//  FakePhone — the app, as far as readback goes
// ─────────────────────────────────────────────────────────────────────────────
class FakePhone : public GraphicsTransport
{
public:
    bool     hasReadback = true;       // declares GFX_CAP_READBACK
    uint32_t latencyMs   = 5;          // back channel delay
    int      stopAfter   = -1;         // >= 0: send only this many PIXEL_DATA frames per answer
    bool     mute        = false;      // answers nothing at all
    std::function<void()> beforeChecksum;   // runs before a checksum answer (to change the picture)

    GFXcanvas16 *surface = nullptr;    // the app's picture at the begin() size
    uint32_t pixelRequests = 0, checksumRequests = 0, maxRequestPixels = 0;

    ~FakePhone() override { join(); delete surface; }

    // ── GraphicsTransport ──
    bool canSend() const override { return connected; }
    uint32_t caps() const override { return GFX_CAPS_BASELINE | GFX_CAP_FONTS | (hasReadback ? GFX_CAP_READBACK : 0); }
    void onPixelReply(PixelReplyFn cb) override { pixelCb = cb; }
    void send(const uint8_t *d, uint16_t len) override
    {
        if (!connected) return;
        wire.insert(wire.end(), d, d + len);
        while (wire.size() >= 4) {
            uint16_t l = wire[1] | (wire[2] << 8);
            if (wire[0] != 0xA5 || l < 1) { printf("  FAIL: bad frame\n"); g_fail++; wire.clear(); return; }
            if (wire.size() < 3u + l) break;
            std::vector<uint8_t> p(wire.begin() + 4, wire.begin() + 3 + l);
            uint8_t op = wire[3];
            wire.erase(wire.begin(), wire.begin() + 3 + l);
            frame(op, p);
        }
    }
    void disconnect() { connected = false; }

private:
    std::vector<uint8_t> wire;
    bool connected = true;
    PixelReplyFn pixelCb;
    std::vector<std::thread> replies;

    void join() { for (auto &t : replies) t.join(); replies.clear(); }

    static int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | (p[1] << 8)); }

    uint16_t px(int32_t x, int32_t y) const
    {
        if (!surface || x < 0 || y < 0 || x >= surface->width() || y >= surface->height()) return 0;
        return surface->getPixel((int16_t)x, (int16_t)y);
    }

    void frame(uint8_t op, const std::vector<uint8_t> &p)
    {
        switch (op) {
        case GFX_CMD_BEGIN: {
            uint16_t w = p[0] | (p[1] << 8), h = p[2] | (p[3] << 8);
            delete surface;
            surface = new GFXcanvas16(w, h);
            break;
        }
        case GFX_CMD_SET_ROTATION:
            if (surface) surface->setRotation(p[0] & 3);
            break;
        case GFX_CMD_READ_CHECKSUM:
        case GFX_CMD_READ_PIXELS: {
            if (!hasReadback || mute || p.size() < 9) break;     // an old app skips unknown ops
            uint8_t id = p[0];
            int16_t x = rd16(&p[1]), y = rd16(&p[3]), w = rd16(&p[5]), h = rd16(&p[7]);
            bool sum = (op == GFX_CMD_READ_CHECKSUM);
            (sum ? checksumRequests : pixelRequests)++;
            if (!sum) maxRequestPixels = std::max(maxRequestPixels, (uint32_t)w * (uint32_t)h);
            join();
            auto cb = pixelCb; uint32_t ms = latencyMs; int stop = stopAfter;
            auto before = beforeChecksum;
            replies.emplace_back([this, cb, ms, stop, sum, id, x, y, w, h, before]() {
                delay(ms);
                if (!cb) return;
                if (!surface) { uint8_t r[6] = { id, BC_PIXEL_NO_SURFACE }; cb(0, sum ? BC_CMD_PIXEL_CHECKSUM : BC_CMD_PIXEL_DATA, r, sum ? 6 : 6); return; }
                if (sum) {
                    if (before) before();
                    std::vector<uint16_t> all;
                    for (int32_t j = 0; j < h; j++) for (int32_t i = 0; i < w; i++) all.push_back(px(x + i, y + j));
                    uint32_t c = ESP32PhoneDisplay::pixelChecksum(all.data(), all.size());
                    uint8_t r[6] = { id, BC_PIXEL_OK, (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16), (uint8_t)(c >> 24) };
                    cb(0, BC_CMD_PIXEL_CHECKSUM, r, 6);
                    return;
                }
                uint32_t total = (uint32_t)w * h, off = 0;
                int frames = 0;
                while (off < total) {
                    if (stop >= 0 && frames >= stop) return;            // the link went quiet
                    uint32_t n = std::min<uint32_t>(GFX_READBACK_CHUNK_PIXELS, total - off);
                    std::vector<uint8_t> f = { id, BC_PIXEL_OK, (uint8_t)off, (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)(off >> 24) };
                    for (uint32_t k = 0; k < n; k++) {
                        uint32_t i = off + k;
                        uint16_t v = px(x + (int32_t)(i % w), y + (int32_t)(i / w));
                        f.push_back(v & 0xFF); f.push_back(v >> 8);
                    }
                    cb(0, BC_CMD_PIXEL_DATA, f.data(), f.size());
                    off += n; frames++;
                }
            });
            break;
        }
        default: break;
        }
    }
};

// A picture with something in every corner, so a shift or a swap shows.
static void drawTestPicture(Adafruit_GFX &g)
{
    g.fillScreen(0x0000);
    g.fillRect(0, 0, 10, 10, 0xF800);                                  // red, top left
    g.fillRect(g.width() - 10, 0, 10, 10, 0x07E0);                     // green, top right
    g.fillRect(0, g.height() - 10, 10, 10, 0x001F);                    // blue, bottom left
    g.fillRect(g.width() - 10, g.height() - 10, 10, 10, 0xFFFF);       // white, bottom right
    g.drawLine(0, 0, g.width() - 1, g.height() - 1, 0xFFE0);
    g.drawCircle(g.width() / 2, g.height() / 2, 30, 0x07FF);
    for (int i = 0; i < 64; i++) g.drawPixel(20 + i, 40, (uint16_t)(i * 1031));   // odd colours
    g.setCursor(30, 60); g.setTextColor(0xF81F); g.print("Capture 123");
}

// ─────────────────────────────────────────────────────────────────────────────
//  Tests
// ─────────────────────────────────────────────────────────────────────────────

static void testChecksumAndPixels()
{
    printf("readChecksum and readPixels match a canvas\n");
    FakePhone ph; ESP32PhoneDisplay d(ph);
    d.begin(320, 240);
    d.flush();
    GFXcanvas16 want(320, 240);
    drawTestPicture(*ph.surface); drawTestPicture(want);

    uint32_t crc = 0;
    CHECK(d.readChecksum(0, 0, 320, 240, &crc), "whole-screen checksum failed");
    CHECK(crc == ESP32PhoneDisplay::pixelChecksum(want, 0, 0, 320, 240), "whole-screen checksum differs");
    CHECK(d.readChecksum(-5, 230, 40, 20, &crc), "off-screen checksum failed");
    CHECK(crc == ESP32PhoneDisplay::pixelChecksum(want, -5, 230, 40, 20), "off-screen checksum differs");

    std::vector<uint16_t> buf(320 * 240);
    CHECK(d.readPixels(0, 0, 320, 240, buf.data()), "whole-screen readPixels failed");
    size_t bad = 0;
    for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) bad += buf[y * 320 + x] != want.getPixel(x, y);
    CHECK(bad == 0, "%zu pixels differ after readPixels", bad);

    std::vector<uint16_t> edge(16);
    CHECK(d.readPixels(316, 238, 4, 4, edge.data()), "edge readPixels failed");
    CHECK(edge[0] == want.getPixel(316, 238) && edge[2 * 4] == 0 && edge[3] == want.getPixel(319, 238),
          "pixels off the bottom should read 0");
}

static void testReadbackRefusals()
{
    printf("Refusals: old app, no begin(), timeout, link gone\n");
    {
        FakePhone ph; ph.hasReadback = false; ESP32PhoneDisplay d(ph);
        d.begin(64, 64);
        uint32_t crc; uint32_t t0 = millis();
        CHECK(!d.readChecksum(0, 0, 8, 8, &crc), "an app without readback must be refused");
        CHECK(millis() - t0 < 50, "refusal should not wait");
        StringPrint out;
        CHECK(!d.captureScreen(out), "capture from an app without readback must fail");
        CHECK(out.s.empty(), "nothing should be printed for a refused capture");
    }
    {
        FakePhone ph; ESP32PhoneDisplay d(ph);                // no begin(): the app has no picture
        uint32_t crc;
        CHECK(!d.readChecksum(0, 0, 8, 8, &crc), "no picture yet must fail");
    }
    {
        FakePhone ph; ph.mute = true; ESP32PhoneDisplay d(ph);
        d.begin(64, 64);
        uint32_t crc; uint32_t t0 = millis();
        CHECK(!d.readChecksum(0, 0, 8, 8, &crc, 150), "a silent app must time out");
        uint32_t took = millis() - t0;
        CHECK(took >= 150 && took < 400, "timeout took %u ms", (unsigned)took);
        ph.mute = false;
        CHECK(d.readChecksum(0, 0, 8, 8, &crc, 500), "readback should recover after a timeout");
    }
    {
        FakePhone ph; ESP32PhoneDisplay d(ph);
        d.begin(64, 64);
        ph.disconnect();
        uint32_t crc;
        CHECK(!d.readChecksum(0, 0, 8, 8, &crc), "no link must fail");
    }
}

static bool writeFile(const char *path, const std::string &s)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fwrite(s.data(), 1, s.size(), f);
    fclose(f);
    return true;
}

static void writeRaw(const char *path, GFXcanvas16 &c, int16_t x, int16_t y, int16_t w, int16_t h)
{
    std::string s;
    for (int32_t j = 0; j < h; j++) for (int32_t i = 0; i < w; i++) {
        int32_t px = x + i, py = y + j;
        uint16_t v = (px >= 0 && py >= 0 && px < c.width() && py < c.height()) ? c.getPixel(px, py) : 0;
        s.push_back((char)(v & 0xFF)); s.push_back((char)(v >> 8));
    }
    writeFile(path, s);
}

static std::string g_captures;     // everything for capture2png.py

static void testCaptureScreen()
{
    printf("captureScreen: whole screen, a rectangle, rotation, and a canvas\n");
    FakePhone ph; ESP32PhoneDisplay d(ph);
    d.begin(320, 240);
    GFXcanvas16 want(320, 240);
    drawTestPicture(*ph.surface); drawTestPicture(want);

    StringPrint out;
    uint32_t t0 = millis();
    CHECK(d.captureScreen(out, "phone"), "whole-screen capture failed");
    printf("  320x240: %zu bytes of text, %u pixel requests (at most %u pixels each), %u ms\n",
           out.s.size(), (unsigned)ph.pixelRequests, (unsigned)ph.maxRequestPixels, (unsigned)(millis() - t0));
    CHECK(ph.maxRequestPixels * 2 <= 4096, "a band of %u pixels is over 4 KB", (unsigned)ph.maxRequestPixels);
    auto L = linesOf(out.s);
    CHECK(L.size() == 240 * 11 + 2, "expected BEGIN + 240 rows of 11 lines + END, got %zu lines", L.size());
    CHECK(L.front() == "GFXCAP BEGIN 2 phone 0 0 320 240", "BEGIN line: %s", L.front().c_str());
    char end[64];
    snprintf(end, sizeof end, "GFXCAP END %08X OK", (unsigned)ESP32PhoneDisplay::pixelChecksum(want, 0, 0, 320, 240));
    CHECK(L.back() == end, "END line: %s, want %s", L.back().c_str(), end);
    CHECK(L[1].rfind("GFXCAP P 0 0 ", 0) == 0 && L[240 * 11].rfind("GFXCAP P 239 300 ", 0) == 0, "rows not numbered 0..239");
    size_t longest = 0;
    for (auto &l : L) longest = std::max(longest, l.size() + 1);
    CHECK(longest <= 110, "a line of %zu bytes may not fit a Serial buffer", longest);
    g_captures += out.s;
    writeRaw("build/phone.raw", want, 0, 0, 320, 240);

    // The same picture from the canvas: identical rows and CRC, only the label differs.
    StringPrint cv;
    ESP32PhoneDisplay::captureCanvas(cv, want, "canvas");
    auto C = linesOf(cv.s);
    CHECK(C.size() == L.size(), "canvas capture has %zu lines", C.size());
    size_t diff = 0;
    for (size_t i = 1; i < std::min(C.size(), L.size()); i++) diff += C[i] != L[i];
    CHECK(diff == 0, "%zu lines differ between the phone and canvas captures", diff);
    g_captures += cv.s;
    writeRaw("build/canvas.raw", want, 0, 0, 320, 240);

    // A rectangle that runs off the right edge, with an awkward label.
    StringPrint r;
    CHECK(d.captureScreen(r, "corner area!", 300, 5, 37, 11), "rectangle capture failed");
    auto R = linesOf(r.s);
    CHECK(R.size() == 24 && R.front() == "GFXCAP BEGIN 2 corner_area_ 300 5 37 11", "rectangle BEGIN: %s", R.front().c_str());
    g_captures += r.s;
    writeRaw("build/corner_area_.raw", want, 300, 5, 37, 11);

    // Rotation 1: the screen is 240 x 320 now.
    d.setRotation(1);
    d.flush();
    want.setRotation(1);
    drawTestPicture(*ph.surface); drawTestPicture(want);
    StringPrint rot;
    CHECK(d.captureScreen(rot, "rot1"), "rotated capture failed");
    auto RL = linesOf(rot.s);
    CHECK(RL.size() == 320 * 8 + 2 && RL.front() == "GFXCAP BEGIN 2 rot1 0 0 240 320", "rotated BEGIN: %s", RL.front().c_str());
    g_captures += rot.s;
    writeRaw("build/rot1.raw", want, 0, 0, 240, 320);
}

static void testCaptureProblems()
{
    printf("captureScreen: the picture changes, the link goes quiet\n");
    FakePhone ph; ESP32PhoneDisplay d(ph);
    d.begin(100, 50);
    drawTestPicture(*ph.surface);

    // Something draws while the capture runs: END says CHANGED.
    ph.beforeChecksum = [&]() { ph.surface->drawPixel(3, 3, 0x1234); };
    StringPrint a;
    CHECK(d.captureScreen(a, "changed"), "capture should still succeed");
    CHECK(linesOf(a.s).back().find(" CHANGED") != std::string::npos, "END should say CHANGED: %s", linesOf(a.s).back().c_str());
    ph.beforeChecksum = nullptr;
    g_captures += a.s;

    // The phone stops after one frame of a band: false, END says FAILED, rows so far are kept.
    ph.stopAfter = 1;
    StringPrint b;
    CHECK(!d.captureScreen(b, "failed", 0, 0, 0, 0, 150), "capture should fail when the phone stops");
    auto B = linesOf(b.s);
    CHECK(!B.empty() && B.back().find(" FAILED") != std::string::npos, "END should say FAILED");
    CHECK(B.front() == "GFXCAP BEGIN 2 failed 0 0 100 50", "BEGIN: %s", B.front().c_str());
    ph.stopAfter = -1;
    // Not added to g_captures: capture2png.py is checked on complete captures.

    StringPrint c;
    CHECK(!d.captureScreen(c, "empty", 200, 0), "a rectangle off the screen must fail");
    CHECK(c.s.empty(), "nothing should be printed for an empty rectangle");
}

// A port with a small transmit buffer: no line may be written before there is room for it.
class SmallPort : public StringPrint
{
public:
    size_t used = 0, overflows = 0;
    int availableForWrite() override { used = used > 64 ? used - 64 : 0; return (int)(128 - used); }
    size_t write(const uint8_t *b, size_t n) override
    {
        if (n > 128 - used) overflows++;
        used = std::min<size_t>(128, used + n);
        return StringPrint::write(b, n);
    }
};
static void testCapturePacing()
{
    GFXcanvas16 c(100, 20);
    SmallPort port;
    ESP32PhoneDisplay::captureCanvas(port, c, "paced");
    CHECK(port.overflows == 0, "%zu lines written without room", port.overflows);
    CHECK(linesOf(port.s).size() == 20 * 4 + 2, "lines: %zu", linesOf(port.s).size());
}

// ...and with a buffer that has room for it, half is left for other printing.
class RoomyPort : public StringPrint
{
public:
    size_t used = 0, most = 0;
    int availableForWrite() override { used = used > 32 ? used - 32 : 0; return (int)(512 - used); }
    size_t write(const uint8_t *b, size_t n) override { used += n; most = std::max(most, used); return StringPrint::write(b, n); }
};
static void testCaptureHeadroom()
{
    GFXcanvas16 c(100, 20);
    RoomyPort port;
    ESP32PhoneDisplay::captureCanvas(port, c, "roomy");
    CHECK(port.most <= 256, "the buffer was filled to %zu of 512", port.most);
}

// Two phones: displays(), setReadSource(), and the request reaching only the chosen one.
static void testReadSource()
{
    FakePhone a, b;
    MultiTransport multi;
    CHECK(multi.add(a) && multi.add(b), "add");
    ESP32PhoneDisplay d(multi);
    d.begin(64, 64);
    GfxDisplayInfo list[4];
    CHECK(d.displays(list, 4) == 2 && list[0].id != list[1].id, "two displays");
    CHECK(!strcmp(list[0].name, "display (1)") || !strcmp(list[0].name, "display (2)"), "shared name: %s", list[0].name);
    uint32_t crc;
    CHECK(d.readChecksum(0, 0, 8, 8, &crc), "default read");
    CHECK(a.checksumRequests == 1 && b.checksumRequests == 0, "the default is the first, and only it is asked");
    const uint32_t second = list[0].id == d.lastReadSource() ? list[1].id : list[0].id;
    CHECK(d.setReadSource(second) && d.readSource() == second, "choose the second");
    CHECK(d.readChecksum(0, 0, 8, 8, &crc), "read the chosen one");
    CHECK(a.checksumRequests == 1 && b.checksumRequests == 1, "only the chosen one is asked: %u %u",
          (unsigned)a.checksumRequests, (unsigned)b.checksumRequests);
    CHECK(!d.setReadSource(9999) && d.readSource() == second, "no such display");
    b.disconnect();
    CHECK(!d.readChecksum(0, 0, 8, 8, &crc, 100), "a chosen display that has gone: no fallback");
    CHECK(a.checksumRequests == 1, "and the other is not asked");
    CHECK(d.setReadSource(0) && d.readChecksum(0, 0, 8, 8, &crc), "back to the default");
}

int main()
{
    Serial.quiet = true;              // the library's [GFX] messages
    testChecksumAndPixels();
    testReadbackRefusals();
    testCaptureScreen();
    testCaptureProblems();
    testReadSource();
    testCapturePacing();
    testCaptureHeadroom();
    if (!writeFile("build/captures.txt", "boot messages and other prints are skipped\n" + g_captures +
                                         "[GFX] trailing lines too\n")) {
        printf("  FAIL: cannot write build/captures.txt\n"); g_fail++;
    }
    if (g_fail) { printf("\n%d readback check(s) FAILED\n", g_fail); return 1; }
    printf("\nAll readback tests passed\n");
    return 0;
}

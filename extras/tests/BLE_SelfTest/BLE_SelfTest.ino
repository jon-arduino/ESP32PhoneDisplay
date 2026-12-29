// Test sketch  |  Transport: BLE
// For: regression test of the phone's picture.
//
// BLE_SelfTest — a regression test that checks the phone's picture by itself
//
// Every page is drawn twice at once: on the iPhone over BLE, and into a GFXcanvas16 in the ESP's
// memory, which Adafruit_GFX draws exactly as a real TFT would.  (The canvas is attached to
// MultiTransport as if it were a TFT, so every drawing call goes to both.)  After each page the
// sketch asks the phone for a checksum of its picture (readChecksum) and compares it with the
// canvas.  When they differ it reads the phone's pixels back in strips (readPixels) and prints
// where they differ.  At the end it prints a summary and shows it on the phone.
//
// No TFT or other hardware is needed: any ESP32 board with BLE.
//
// The phone answers from its picture at the size given to begin(), before the app scales it up
// for the iPhone screen, so the two line up pixel for pixel.  The canvas needs 2 bytes per pixel:
// with PSRAM the test runs at 320x240 (150 KB); without it, the sketch falls back to 240x180 or
// 160x120 so the canvas fits in internal RAM next to the BLE stack.
//
// Controls:
//   iPhone toolbar  Run = run all pages again
//   Serial Monitor  r = run all pages again, 1..7 = run one page
//
// When a page fails, the sketch also prints the part of the screen that differs twice, as the
// phone shows it and as the canvas expected it, in the text form that
// extras/tools/capture2png.py turns into PNGs (p2-phone.png, p2-expected.png).  Set
// CAPTURE_ON_FAIL to 0 to turn that off.
//
// Needs a RemoteGFX app with pixel readback (feature GFX_CAP_READBACK).  An older app is
// reported as "no pixel readback" and every page as an ERROR.

#include <ESP32PhoneDisplay.h>
// Define SELFTEST_WIFI to run over WiFi instead of Bluetooth, for example with the iOS Simulator,
// which has no Bluetooth.  WiFi details then come from secrets.h next to this file.
#ifdef SELFTEST_WIFI
#include <transport/WiFiTransport.h>
#include "secrets.h"
// The iOS Simulator can stall for a few seconds just after the app starts; give it time.
const uint32_t SETTLE_MS = 5000;
#else
#include <transport/BleTransport.h>
const uint32_t SETTLE_MS = 300;
#endif
#include <transport/MultiTransport.h>

#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <Fonts/TomThumb.h>

#define CAPTURE_ON_FAIL 1          // print PNG captures of a failing page's differing area

// ── Colours (RGB565) ──────────────────────────────────────────────────────────
#define BLACK    0x0000
#define WHITE    0xFFFF
#define RED      0xF800
#define GREEN    0x07E0
#define BLUE     0x001F
#define CYAN     0x07FF
#define MAGENTA  0xF81F
#define YELLOW   0xFFE0
#define ORANGE   0xFD20
#define DKGREY   0x4208
#define LTGREY   0xC618

#ifdef SELFTEST_WIFI
WiFiTransport     phone(WIFI_SSID, WIFI_PASSWORD);
#else
BleTransport      phone;
#endif
MultiTransport    transport;       // the phone + the canvas (as the "TFT")
ESP32PhoneDisplay display(transport);
GFXcanvas16      *canvas = nullptr;
uint16_t          DISP_W = 0, DISP_H = 0;

static volatile bool    _runPending = false;
static volatile uint8_t _keyPending = 0;

// ── Pages ─────────────────────────────────────────────────────────────────────
void pageShapes();
void pageClipping();
void pageText();
void pageFonts();
void pageBitmaps();
void pageRotation1();
void pageRotation2();

struct Page { const char *name; void (*draw)(); uint8_t rotation; };
const Page PAGES[] = {
    { "Shapes",     pageShapes,    0 },
    { "Clipping",   pageClipping,  0 },
    { "Text",       pageText,      0 },
    { "Fonts",      pageFonts,     0 },
    { "Bitmaps",    pageBitmaps,   0 },
    { "Rotation 1", pageRotation1, 1 },
    { "Rotation 2", pageRotation2, 2 },
};
const int NUM_PAGES = sizeof(PAGES) / sizeof(PAGES[0]);

// RES_ because the ESP32 core 2.x headers already define FAIL.
enum Result : uint8_t { RES_NOT_RUN, RES_PASS, RES_FAIL, RES_ERROR };
Result   results[NUM_PAGES];
uint32_t diffCount[NUM_PAGES];

bool allocCanvas();
void runAll();
Result runPage(int i);
void captureDiff(int i, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t W, int16_t H);
void showSummary();

// ── setup / loop ──────────────────────────────────────────────────────────────

void setup()
{
    Serial.begin(115200);
    delay(200);

    // Allocate the canvas before BLE starts, while the biggest block of RAM is still free.
    if (!allocCanvas()) {
        Serial.println("[SelfTest] not enough RAM for even a 160x120 canvas -- stopping");
        while (true) delay(1000);
    }

    phone.setDeviceName("SelfTest");
    transport.add(phone);
    transport.add(*canvas);        // every drawing call also goes to the canvas
    transport.onDisplayAvailable([](bool available) { if (available) _runPending = true; });
    transport.onKey([](uint8_t key) { _keyPending = key; });
    phone.begin();

    Serial.println("[SelfTest] Ready as 'SelfTest' — connect from the iPhone app");
    Serial.println("[SelfTest] r = run all pages, 1..7 = run one page");
}

void loop()
{
    while (Serial.available()) {
        char c = Serial.read();
        if (c == 'r') _runPending = true;
        if (c >= '1' && c < '1' + NUM_PAGES && phone.canSend()) {
            int i = c - '1';
            results[i] = runPage(i);
            showSummary();
        }
    }
    if (_keyPending) { _keyPending = 0; _runPending = true; }     // toolbar "Run"

    if (_runPending && phone.canSend()) {
        _runPending = false;
        delay(SETTLE_MS);           // let the phone settle after connecting
        runAll();
    }
    delay(20);
}

// Biggest canvas that fits: 320x240 needs PSRAM, the smaller ones fit in internal RAM.
bool allocCanvas()
{
    static const uint16_t sizes[][2] = { {320, 240}, {240, 180}, {160, 120} };
    for (auto &s : sizes) {
        canvas = new GFXcanvas16(s[0], s[1]);
        if (canvas && canvas->getBuffer()) {
            DISP_W = s[0]; DISP_H = s[1];
            Serial.printf("[SelfTest] canvas %u x %u (%u KB)%s\n", DISP_W, DISP_H,
                          (unsigned)(DISP_W * DISP_H * 2 / 1024), psramFound() ? ", PSRAM found" : ", no PSRAM");
            return true;
        }
        delete canvas;
        canvas = nullptr;
    }
    return false;
}

// ── Running the pages ─────────────────────────────────────────────────────────

void startPage(const char *title, uint8_t rotation)
{
    display.setRotation(0);
    display.begin(DISP_W, DISP_H);
    display.setTitle(title);
    display.clearButtons();
    display.setButton1("Run");
    display.setRotation(rotation);
    display.fillScreen(BLACK);
    display.setFont(nullptr);
    display.setTextSize(1);
    display.setTextWrap(true);
    display.setCursor(0, 0);
}

void runAll()
{
    // The version answer tells us whether this app can read back at all.
    uint32_t t0 = millis();
    display.flush();
    while (!transport.entryKnown(0) && millis() - t0 < 1000) delay(10);
    if (!display.supports(GFX_CAP_READBACK)) {
        Serial.println("[SelfTest] this app has no pixel readback -- update RemoteGFX");
    }

    Serial.println("\n[SelfTest] ===== run =====");
    for (int i = 0; i < NUM_PAGES; i++) {
        if (!phone.canSend()) { Serial.println("[SelfTest] phone went away -- stopping"); return; }
        results[i] = runPage(i);
    }
    showSummary();
}

// Compare the whole screen by checksum.  On a mismatch, compare strips of rows by checksum and
// read back only the strips that differ, so a small difference costs little BLE time.
Result runPage(int i)
{
    const Page &p = PAGES[i];
    char title[24];
    snprintf(title, sizeof title, "%d %s", i + 1, p.name);
    startPage(title, p.rotation);
    p.draw();
    display.flush();

    const int16_t W = display.width(), H = display.height();
    uint32_t want = ESP32PhoneDisplay::pixelChecksum(*canvas, 0, 0, W, H);
    uint32_t got  = 0;
    uint32_t t0   = millis();
    if (!display.readChecksum(0, 0, W, H, &got, 3000)) {
        Serial.printf("[SelfTest] %-12s ERROR  (no checksum from the phone)\n", title);
        return RES_ERROR;
    }
    if (got == want) {
        Serial.printf("[SelfTest] %-12s PASS   (%lu ms)\n", title, (unsigned long)(millis() - t0));
        diffCount[i] = 0;
        return RES_PASS;
    }

    const int16_t STRIP = 8;
    static uint16_t buf[320 * STRIP];
    uint32_t diffs = 0, shown = 0;
    int16_t  x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (int16_t y = 0; y < H; y += STRIP) {
        int16_t rows = min<int16_t>(STRIP, H - y);
        uint32_t s = 0;
        if (!display.readChecksum(0, y, W, rows, &s, 3000)) return RES_ERROR;
        if (s == ESP32PhoneDisplay::pixelChecksum(*canvas, 0, y, W, rows)) continue;
        if (!display.readPixels(0, y, W, rows, buf, 3000)) return RES_ERROR;
        for (int16_t r = 0; r < rows; r++) {
            for (int16_t x = 0; x < W; x++) {
                uint16_t phone = buf[r * W + x], expect = canvas->getPixel(x, y + r);
                if (phone == expect) continue;
                diffs++;
                x0 = min(x0, x); x1 = max(x1, x);
                y0 = min<int16_t>(y0, y + r); y1 = max<int16_t>(y1, y + r);
                if (shown++ < 8)
                    Serial.printf("             (%d,%d) phone 0x%04X, expected 0x%04X\n", x, y + r, phone, expect);
            }
        }
    }
    diffCount[i] = diffs;
    if (diffs == 0) {                     // whole-screen checksum differed but no pixel did: odd
        Serial.printf("[SelfTest] %-12s FAIL   (checksums differ, pixels agree?)\n", title);
        return RES_FAIL;
    }
    Serial.printf("[SelfTest] %-12s FAIL   %lu pixels differ, inside x %d..%d, y %d..%d (%lu ms)\n",
                  title, (unsigned long)diffs, x0, x1, y0, y1, (unsigned long)(millis() - t0));
#if CAPTURE_ON_FAIL
    captureDiff(i, x0, y0, x1, y1, W, H);
#endif
    return RES_FAIL;
}

// The area that differs, with a margin of 4 pixels, as the phone shows it and as expected.
void captureDiff(int i, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t W, int16_t H)
{
    x0 = max<int16_t>(0, x0 - 4); y0 = max<int16_t>(0, y0 - 4);
    x1 = min<int16_t>(W - 1, x1 + 4); y1 = min<int16_t>(H - 1, y1 + 4);
    char phone[16], expect[16];
    snprintf(phone, sizeof phone, "p%d-phone", i + 1);
    snprintf(expect, sizeof expect, "p%d-expected", i + 1);
    Serial.printf("             capture of x %d..%d, y %d..%d follows (capture2png.py makes %s.png and %s.png)\n",
                  x0, x1, y0, y1, phone, expect);
    display.captureScreen(Serial, phone, x0, y0, x1 - x0 + 1, y1 - y0 + 1, 3000);
    ESP32PhoneDisplay::captureCanvas(Serial, *canvas, expect, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

void showSummary()
{
    int pass = 0, fail = 0, err = 0;
    for (int i = 0; i < NUM_PAGES; i++) {
        if (results[i] == RES_PASS) pass++;
        if (results[i] == RES_FAIL) fail++;
        if (results[i] == RES_ERROR) err++;
    }
    Serial.printf("[SelfTest] %d passed, %d failed, %d errors\n", pass, fail, err);

    startPage(fail || err ? "Self test: FAIL" : "Self test: PASS", 0);
    display.setTextSize(DISP_W >= 240 ? 2 : 1);
    display.setTextWrap(false);
    for (int i = 0; i < NUM_PAGES; i++) {
        static const char *word[] = { "-", "PASS", "FAIL", "ERROR" };
        static const uint16_t col[] = { LTGREY, GREEN, RED, ORANGE };
        display.setTextColor(col[results[i]]);
        display.setCursor(8, 8 + i * (DISP_W >= 240 ? 20 : 12));
        display.printf("%d %-10s %s", i + 1, PAGES[i].name, word[results[i]]);
    }
    display.flush();
}

// ── 1. Shapes ─────────────────────────────────────────────────────────────────
void pageShapes()
{
    const int16_t W = display.width(), H = display.height();
    display.drawRect(0, 0, W, H, WHITE);
    display.fillRect(6, 6, W / 4, H / 6, RED);
    display.drawRect(W / 4 + 12, 6, W / 4, H / 6, GREEN);
    display.drawFastHLine(6, H / 6 + 12, W - 12, YELLOW);
    display.drawFastVLine(W - 8, 6, H / 2, CYAN);

    // Lines in every direction from a centre: the Bresenham steps must match.
    const int16_t cx = W / 4, cy = H / 2, r = min(W, H) / 5;
    for (int a = 0; a < 16; a++) {
        float t = a * 3.14159265f / 8;
        display.drawLine(cx, cy, cx + (int16_t)(r * cosf(t)), cy + (int16_t)(r * sinf(t)), a & 1 ? MAGENTA : WHITE);
    }

    display.drawCircle(W / 2 + 10, H / 2, r, GREEN);
    display.fillCircle(W / 2 + 10, H / 2, r / 2, BLUE);
    display.drawRoundRect(W * 3 / 4 - 10, H / 2 - r, r + 10, r, 6, ORANGE);
    display.fillRoundRect(W * 3 / 4 - 10, H / 2 + 4, r + 10, r, 9, YELLOW);
    display.drawTriangle(10, H - 10, W / 4, H * 3 / 4, W / 3, H - 6, WHITE);
    display.fillTriangle(W / 2, H - 8, W * 2 / 3, H * 3 / 4 + 4, W - 20, H - 14, CYAN);
    for (int16_t i = 0; i < 20; i++) display.drawPixel(W / 2 - 20 + i * 2, H * 3 / 4 - 6, WHITE);
}

// ── 2. Shapes that run off every edge (the app must clip, not skip) ──────────
void pageClipping()
{
    const int16_t W = display.width(), H = display.height();
    display.fillRect(-20, 10, 50, 20, RED);                 // off the left
    display.fillRect(W - 30, 40, 60, 20, GREEN);            // off the right
    display.fillRect(W / 2 - 15, -12, 30, 30, BLUE);        // off the top
    display.fillRect(W / 2 - 15, H - 15, 30, 40, YELLOW);   // off the bottom
    display.drawCircle(0, H / 2, 30, CYAN);
    display.fillCircle(W, H / 2, 25, MAGENTA);
    display.drawRoundRect(-10, H - 40, 60, 60, 10, ORANGE);
    display.fillRoundRect(W - 50, -10, 70, 40, 12, WHITE);
    display.drawLine(-30, -30, W + 30, H + 30, WHITE);
    display.drawLine(W + 20, -10, -20, H + 10, LTGREY);
    display.fillTriangle(-20, H / 3, 40, H / 3 + 20, -10, H / 3 + 50, GREEN);
    display.drawFastHLine(-10, H / 4, W + 20, DKGREY);
    display.drawFastVLine(W / 3, -10, H + 20, DKGREY);
    display.drawPixel(-1, 5, RED);                          // off screen: nothing
    display.drawPixel(W - 1, H - 1, RED);                   // the last pixel
}

// ── 3. Built-in font ──────────────────────────────────────────────────────────
void pageText()
{
    const int16_t W = display.width();
    display.setTextColor(WHITE);
    display.setCursor(4, 4);
    display.print("Size 1: Hello, gjpqy 0123!");
    display.setTextSize(2);
    display.setTextColor(YELLOW, BLUE);                     // background box
    display.setCursor(4, 18);
    display.print("Size 2 bg");
    display.setTextSize(3);
    display.setTextColor(GREEN);
    display.setCursor(4, 40);
    display.print("Big3");
    display.setTextSize(1);
    display.setTextColor(CYAN);
    display.setCursor(4, 70);
    display.print("This line is long enough to wrap at the right edge and carry on below.");
    display.cp437(true);
    display.setTextColor(ORANGE);
    display.setCursor(4, W >= 240 ? 100 : 94);
    for (uint8_t c = 176; c < 200; c++) display.write(c);   // box-drawing characters
    display.cp437(false);
    display.setTextColor(LTGREY);
    display.println();
    display.println("println: next line at x = 0");
}

// ── 4. GFXfonts sent by the ESP ───────────────────────────────────────────────
void pageFonts()
{
    display.setTextColor(WHITE);
    display.setFont(&FreeSans9pt7b);
    display.setCursor(4, 20);
    display.print("FreeSans 9pt gjpqy");
    display.setFont(&FreeMonoBold12pt7b);
    display.setTextColor(YELLOW);
    display.setCursor(4, 50);
    display.print("Mono 12 iW");
    display.setFont(&TomThumb);
    display.setTextColor(CYAN);
    display.setCursor(4, 70);
    display.print("TomThumb tiny 0123 ABC abc");
    display.setTextSize(2);
    display.setCursor(4, 95);
    display.print("Tom x2");
    display.setTextSize(1);
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(GREEN, RED);                       // bg is ignored for GFXfonts
    display.setCursor(4, 125);
    display.print("No red box");
    display.setFont(nullptr);                               // back to built-in: baseline moves up 6
    display.print(" built-in");
}

// ── 5. Bitmaps ────────────────────────────────────────────────────────────────
static const uint8_t SMILEY[] = {    // 16x16, 1 bit, MSB first
    0x07, 0xE0, 0x18, 0x18, 0x20, 0x04, 0x40, 0x02, 0x4C, 0x32, 0x8C, 0x31, 0x80, 0x01, 0x80, 0x01,
    0x80, 0x01, 0x88, 0x11, 0x84, 0x21, 0x43, 0xC2, 0x40, 0x02, 0x20, 0x04, 0x18, 0x18, 0x07, 0xE0,
};

void pageBitmaps()
{
    display.drawBitmap(8, 8, SMILEY, 16, 16, YELLOW);               // transparent background
    display.drawBitmap(32, 8, SMILEY, 16, 16, BLACK, CYAN);         // with background
    display.drawBitmap(-8, 40, SMILEY, 16, 16, WHITE);              // half off the left edge

    static uint16_t grad[32 * 24];                                  // RGB565 gradient
    for (int y = 0; y < 24; y++)
        for (int x = 0; x < 32; x++)
            grad[y * 32 + x] = (x << 11) | ((y * 63 / 23) << 5) | (31 - x);   // red across, green down
    display.drawRGBBitmap(60, 8, grad, 32, 24);
    display.drawRGBBitmap(display.width() - 16, 40, grad, 32, 24);  // off the right edge
}

// ── 6 and 7. Rotation ─────────────────────────────────────────────────────────
void rotatedPage(const char *label)
{
    const int16_t W = display.width(), H = display.height();
    display.drawRect(0, 0, W, H, WHITE);
    display.fillRect(0, 0, 20, 10, RED);                    // marks the top-left corner
    display.fillTriangle(W - 1, H - 1, W - 30, H - 1, W - 1, H - 20, GREEN);
    display.drawLine(0, 0, W - 1, H - 1, CYAN);
    display.setTextColor(YELLOW);
    display.setTextSize(2);
    display.setCursor(26, 14);
    display.print(label);
    display.setFont(&FreeSans9pt7b);
    display.setTextSize(1);
    display.setCursor(10, H / 2);
    display.print("Top-left is red");
    display.setFont(nullptr);
}

void pageRotation1() { rotatedPage("Rotation 1"); }
void pageRotation2() { rotatedPage("Rotation 2"); }

// Test sketch  |  Transport: BLE + TFT
// For: clipping, phone against a real TFT.
//
// BLE_TftClipTest — checks that the phone clips off-screen shapes like a real TFT
//
// A real TFT clips: draw a circle half off the edge and you see half a circle.
// This sketch draws every kind of shape partly off screen, one test per page,
// on the 320x480 TFT of the ESP32RemoteTFT hardware AND on the iPhone over BLE
// at the same time. Hold them side by side: the two should match pixel for
// pixel. Each page also says in the middle what you should see.
//
// Hardware, pins and libraries: see TftBoard.h in this folder (same file as
// ESP32WebDisplay's remote_GFX_Demo). It picks the ESP32-S3 (N16R8) wiring
// automatically on an S3 board, and the DevKit V1 wiring otherwise. No TFT?
// The sketch still runs on the phone alone; Serial reports "not ready".
//
// Controls:
//   iPhone toolbar  Prev / Next
//   BOOT button     next page (GPIO0)
//   Serial Monitor  n = next, p = previous, r = redraw this page
//
// Pages 1–9 run in rotation 0; the last three repeat a mixed page in
// rotations 1, 2 and 3.
//
// What to look for: shapes run right up to the screen edge and are cut off
// there. A shape that is missing, stops short of the edge, or differs from the
// TFT means the app skipped or mis-clipped that command.

#include <ESP32PhoneDisplay.h>
#include <transport/BleTransport.h>
#include <transport/MultiTransport.h>
#include "TftBoard.h"          // the TFT (this folder)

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

// ── Display dimensions (rotation 0) — the TFT's own size ─────────────────────
#define DISP_W  TftPins::width     // 320
#define DISP_H  TftPins::height    // 480

#define NEXT_BUTTON_PIN  0         // BOOT button (GPIO 0 on DevKit and S3). -1 = none.

BleTransport      ble;
MultiTransport    transport;       // phone over BLE + the TFT
ESP32PhoneDisplay display(transport);

// ── Flags — set on the BLE task, handled in loop() ────────────────────────────
static volatile bool    _redrawPending = true;   // draw page 1 at start (TFT)
static volatile uint8_t _keyPending    = 0;      // '1' = Prev, '2' = Next

// ── Pages ─────────────────────────────────────────────────────────────────────
void pageLines();
void pageFastLines();
void pageRects();
void pageRoundRects();
void pageCircles();
void pageTriangles();
void pageText();
void pageDescenders();
void pageBitmaps();
void pageRotated();

struct Page { const char *title; void (*draw)(); uint8_t rotation; };

const Page PAGES[] = {
    { "1 Lines",        pageLines,       0 },
    { "2 H/V lines",    pageFastLines,   0 },
    { "3 Rects",        pageRects,       0 },
    { "4 Round rects",  pageRoundRects,  0 },
    { "5 Circles",      pageCircles,     0 },
    { "6 Triangles",    pageTriangles,   0 },
    { "7 Text",         pageText,        0 },
    { "8 Descenders",   pageDescenders,  0 },
    { "9 Bitmaps",      pageBitmaps,     0 },
    { "10 Rotation 1",  pageRotated,     1 },
    { "11 Rotation 2",  pageRotated,     2 },
    { "12 Rotation 3",  pageRotated,     3 },
};
const int NUM_PAGES = sizeof(PAGES) / sizeof(PAGES[0]);
int page = 0;

void drawPage();
void pollButton();

// ── setup() ──────────────────────────────────────────────────────────────────

void setup()
{
    Serial.begin(115200);

    // The TFT first: it must be ready before the sketch draws.
    if (!tftBegin()) Serial.println("[TFT] not ready: continuing with the phone only");

#if NEXT_BUTTON_PIN >= 0
    pinMode(NEXT_BUTTON_PIN, INPUT_PULLUP);
#endif

    ble.setDeviceName("ClipTest");

    // Add both displays BEFORE ble.begin(); use the MultiTransport's callbacks.
    transport.add(ble);
    transport.add(tft);

    // The phone says "display available" after every (re)connect and when the
    // app returns from the background. It is blank then: redraw the page
    // (the TFT redraws too, which keeps the two in step).
    transport.onDisplayAvailable([](bool available) { if (available) _redrawPending = true; });
    transport.onRedrawRequest([]() { _redrawPending = true; });
    transport.onKey([](uint8_t key) { _keyPending = key; });

    ble.begin();
    Serial.println("[ClipTest] Advertising as 'ClipTest' — connect from the iPhone app");
    Serial.println("[ClipTest] n = next, p = previous, r = redraw;  BOOT = next");
}

// ── loop() ───────────────────────────────────────────────────────────────────

void loop()
{
    while (Serial.available()) {
        char c = Serial.read();
        if (c == 'n') _keyPending = '2';
        if (c == 'p') _keyPending = '1';
        if (c == 'r') _redrawPending = true;
    }
    pollButton();

    if (_keyPending) {
        uint8_t key = _keyPending;
        _keyPending = 0;
        if (key == '2') page = (page + 1) % NUM_PAGES;
        if (key == '1') page = (page + NUM_PAGES - 1) % NUM_PAGES;
        _redrawPending = true;
    }

    if (_redrawPending && transport.canSend()) {
        _redrawPending = false;
        drawPage();
    }

    delay(20);
}

void pollButton()
{
#if NEXT_BUTTON_PIN >= 0
    static bool     wasDown = false;
    static uint32_t lastMs  = 0;
    bool down = digitalRead(NEXT_BUTTON_PIN) == LOW;
    if (down && !wasDown && millis() - lastMs > 200) { _keyPending = '2'; lastMs = millis(); }
    wasDown = down;
#endif
}

// ── Helpers ───────────────────────────────────────────────────────────────────

// Short "what you should see" note, drawn in the middle band of the screen,
// well away from the edges so it never needs clipping itself.
void note(int line, const char *text)
{
    display.setTextWrap(false);
    display.setTextSize(1);
    display.setTextColor(LTGREY, BLACK);
    display.setCursor(8, display.height() / 2 - 20 + line * 10);
    display.print(text);
}

void drawPage()
{
    const Page &p = PAGES[page];

    // Back to rotation 0 first, so the TFT is 320 x 480 when begin() checks it.
    display.setRotation(0);
    display.begin(DISP_W, DISP_H);       // phone starts a clean session
    display.setTitle(p.title);
    display.setButton1("Prev");
    display.setButton2("Next");

    display.setRotation(p.rotation);
    display.fillScreen(BLACK);
    p.draw();
    display.flush();

    Serial.printf("[ClipTest] page %s (rotation %d)\n", p.title, p.rotation);
}

// ── 1. Lines (drawLine) ───────────────────────────────────────────────────────
void pageLines()
{
    const int W = display.width(), H = display.height();
    const int cx = W / 2, cy = H / 2;

    // One end on screen, the other far off each edge.
    display.drawLine(cx, cy, -100,    cy - 60,  RED);      // off left
    display.drawLine(cx, cy, W + 100, cy - 60,  GREEN);    // off right
    display.drawLine(cx, cy, cx - 40, -100,     CYAN);     // off top
    display.drawLine(cx, cy, cx + 40, H + 100,  YELLOW);   // off bottom
    display.drawLine(cx, cy, -3000,   -3000,    MAGENTA);  // far off top-left corner

    // Both ends off screen, crossing it: a full band across the screen.
    display.drawLine(-50, 40, W + 50, 70, ORANGE);
    display.drawLine(30, -50, 60, H + 50, ORANGE);

    // Both ends off screen, not crossing it: draws nothing.
    display.drawLine(-200, 10, -10, 300, WHITE);

    note(0, "Five lines from the centre run off");
    note(1, "each edge and corner.");
    note(2, "Two orange lines cross the whole");
    note(3, "screen. No white line anywhere.");
}

// ── 2. Fast horizontal / vertical lines ──────────────────────────────────────
void pageFastLines()
{
    const int W = display.width(), H = display.height();

    display.drawFastHLine(-50,     30, 120,  RED);     // off left
    display.drawFastHLine(W - 70,  50, 120,  GREEN);   // off right
    display.drawFastHLine(-50,     70, W + 100, CYAN); // off both sides
    display.drawFastVLine(30,  -50,     120, YELLOW);  // off top
    display.drawFastVLine(60,  H - 70,  120, MAGENTA); // off bottom
    display.drawFastVLine(W - 30, -50, H + 100, ORANGE); // off top and bottom

    // drawLine with equal x or y takes the same path.
    display.drawLine(-80, H - 30, W + 80, H - 30, WHITE);

    note(0, "Red, green, cyan run off left/right.");
    note(1, "Yellow, magenta, orange run off");
    note(2, "top/bottom. White crosses the");
    note(3, "screen near the bottom.");
}

// ── 3. Rectangles ────────────────────────────────────────────────────────────
void pageRects()
{
    const int W = display.width(), H = display.height();

    display.fillRect(-30, -30, 70, 70, RED);          // top-left corner
    display.fillRect(W - 40, -30, 70, 70, GREEN);     // top-right corner
    display.fillRect(-30, H - 40, 70, 70, BLUE);      // bottom-left corner
    display.fillRect(W - 40, H - 40, 70, 70, YELLOW); // bottom-right corner

    display.drawRect(-20, 70, 60, 50, CYAN);          // outline off left
    display.drawRect(W - 40, 70, 60, 50, MAGENTA);    // outline off right
    display.drawRect(80, -20, 80, 50, ORANGE);        // outline off top
    display.drawRect(80, H - 30, 80, 50, WHITE);      // outline off bottom

    note(0, "A filled square in each corner,");
    note(1, "cut off by both edges.");
    note(2, "Four outlines show three sides");
    note(3, "each, open toward the edge.");
}

// ── 4. Round rectangles ──────────────────────────────────────────────────────
void pageRoundRects()
{
    const int W = display.width(), H = display.height();

    display.fillRoundRect(-40, 20, 100, 70, 15, RED);       // off left
    display.fillRoundRect(W - 60, 20, 100, 70, 15, GREEN);  // off right
    display.drawRoundRect(70, -30, 100, 70, 15, CYAN);      // off top
    display.drawRoundRect(70, H - 40, 100, 70, 15, YELLOW); // off bottom
    display.fillRoundRect(-40, H - 110, 100, 60, 20, BLUE); // off left, low
    display.drawRoundRect(W - 60, H - 110, 100, 60, 20, MAGENTA);

    note(0, "Each round rect has its rounded");
    note(1, "corners on screen and its body");
    note(2, "cut straight off at the edge.");
}

// ── 5. Circles ───────────────────────────────────────────────────────────────
void pageCircles()
{
    const int W = display.width(), H = display.height();

    display.fillCircle(0, 0, 40, RED);                 // centred on top-left corner
    display.fillCircle(W, H / 3, 35, GREEN);           // centred on right edge
    display.drawCircle(W / 2, 0, 30, CYAN);            // centred on top edge
    display.drawCircle(0, H - 60, 45, YELLOW);         // centred on left edge
    display.fillCircle(W, H, 50, BLUE);                // centred on bottom-right corner

    // Huge circle, centre far off screen: only an arc shows.
    display.drawCircle(W / 2, H + 900, 1000, MAGENTA);
    // Huge filled circle covering a band at the top-right.
    display.fillCircle(W + 2000, H / 2, 2050, DKGREY);

    note(0, "Quarter and half circles at the");
    note(1, "corners and edges. A magenta arc");
    note(2, "near the bottom, a grey band on");
    note(3, "the right edge.");
}

// ── 6. Triangles ─────────────────────────────────────────────────────────────
void pageTriangles()
{
    const int W = display.width(), H = display.height();

    display.fillTriangle(20, 40, 100, 40, -3000, 120, RED);      // one vertex far left
    display.fillTriangle(W - 20, 140, W - 100, 140, W + 3000, 60, GREEN); // far right
    display.drawTriangle(W / 2, H - 60, W / 2 - 40, H + 50, W / 2 + 40, H + 50, CYAN); // tip on screen
    display.drawTriangle(-60, H - 80, 40, H - 40, -60, H + 20, YELLOW); // off left
    display.fillTriangle(W / 2 - 30, -40, W / 2 + 30, -40, W / 2, 30, MAGENTA); // point down from top

    note(0, "Red wedge runs off left, green off");
    note(1, "right. Magenta point hangs from the");
    note(2, "top. Cyan and yellow outlines are");
    note(3, "open where they leave the screen.");
}

// ── 7. Text ──────────────────────────────────────────────────────────────────
void pageText()
{
    const int W = display.width(), H = display.height();

    display.setTextWrap(false);

    display.setTextSize(2);
    display.setTextColor(WHITE);
    display.setCursor(W - 70, 20);
    display.print("RIGHT EDGE");             // runs off right

    display.setTextColor(YELLOW, BLUE);
    display.setCursor(-30, 50);
    display.print("LEFT EDGE");              // starts off left, with background

    display.setTextSize(3);
    display.setTextColor(GREEN);
    display.setCursor(20, -10);
    display.print("TOP");                    // top rows cut off

    display.setTextColor(RED, DKGREY);
    display.setCursor(20, H - 12);
    display.print("BOTTOM");                 // bottom rows cut off, with background

    display.setTextSize(1);
    display.setTextColor(CYAN);
    display.setCursor(W - 40, 100);
    display.print("size 1 off right");

    note(0, "Size 2 and 3 text is cut through");
    note(1, "the letters at every edge, not");
    note(2, "missing whole letters.");
}

// ── 8. Descenders and text background ────────────────────────────────────────
void pageDescenders()
{
    display.setTextWrap(false);

    int y = 10;
    for (uint8_t s = 1; s <= 3; s++) {
        display.setTextSize(s);
        display.setTextColor(WHITE);
        display.setCursor(8, y);
        display.print("gjpqy Ag");
        y += 8 * s + 4;

        display.setTextColor(YELLOW, BLUE);
        display.setCursor(8, y);
        display.print("gjpqy Ag");
        y += 8 * s + 4;
    }

    // Two lines with backgrounds stacked tight: the lower one must not be
    // painted over by the upper one's background.
    display.setTextSize(2);
    display.setTextColor(BLACK, YELLOW);
    display.setCursor(8, y + 4);
    display.print("upper line");
    display.setTextColor(BLACK, CYAN);
    display.setCursor(8, y + 4 + 16);
    display.print("lower line");

    note(6, "g j p q y show their full tails.");
    note(7, "Blue backgrounds end right under");
    note(8, "each line, nothing spills below.");
}

// ── 9. Bitmaps (these already clipped; check they still do) ──────────────────
static const uint8_t smiley[] = {   // 16 x 16, 1 bit, MSB first
    0x07, 0xE0, 0x18, 0x18, 0x20, 0x04, 0x40, 0x02,
    0x4C, 0x32, 0x8C, 0x31, 0x80, 0x01, 0x80, 0x01,
    0x80, 0x01, 0x88, 0x11, 0x84, 0x21, 0x43, 0xC2,
    0x40, 0x02, 0x20, 0x04, 0x18, 0x18, 0x07, 0xE0,
};
static uint16_t gradient[32 * 32];

void pageBitmaps()
{
    const int W = display.width(), H = display.height();

    for (int j = 0; j < 32; j++)
        for (int i = 0; i < 32; i++)
            gradient[j * 32 + i] = ((i * 31 / 31) << 11) | ((j * 63 / 31) << 5) | 0x0F;

    display.drawBitmap(-8, 30, smiley, 16, 16, YELLOW);            // half off left
    display.drawBitmap(W - 8, 30, smiley, 16, 16, WHITE, BLUE);    // half off right
    display.drawRGBBitmap(-16, H - 60, gradient, 32, 32);          // half off left
    display.drawRGBBitmap(W - 16, -16, gradient, 32, 32);          // top-right corner
    display.drawRGBBitmap(W / 2 - 16, H - 16, gradient, 32, 32);   // half off bottom

    note(0, "Half smileys at the left and right");
    note(1, "edges. Colour squares cut off at");
    note(2, "the left, top-right and bottom.");
}

// ── 10–12. Mixed test in rotations 1, 2, 3 ───────────────────────────────────
void pageRotated()
{
    const int W = display.width(), H = display.height();

    display.fillRect(-20, -20, 60, 40, RED);               // top-left corner
    display.fillCircle(W, 0, 30, GREEN);                   // top-right corner
    display.drawLine(W / 2, H / 2, -100, H + 100, CYAN);   // off bottom-left
    display.fillTriangle(W - 10, H - 10, W + 200, H - 60, W - 60, H + 200, YELLOW);

    display.setTextWrap(false);
    display.setTextSize(2);
    display.setTextColor(WHITE);
    display.setCursor(W - 50, H / 2 - 40);
    display.print("EDGE");

    note(0, "Red top-left, green top-right,");
    note(1, "yellow bottom-right, cyan line to");
    note(2, "bottom-left, EDGE cut at right.");
    note(3, "Same layout as seen in this rotation.");
}

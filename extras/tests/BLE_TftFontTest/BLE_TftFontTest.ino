// Test sketch  |  Transport: BLE + TFT
// For: fonts, phone against a real TFT.
//
// BLE_TftFontTest — checks that GFXfonts look the same on the phone as on a real TFT
//
// setFont() asks the phone whether it already keeps a font the first time the font is used on a
// connection, and sends it only if not (nothing is built into the app; the app keeps every font it
// receives, across launches). This sketch draws text in many fonts, one test per page, on the
// 320x480 TFT of the ESP32RemoteTFT hardware AND on the iPhone over BLE at the same time. Hold them
// side by side: the two should match pixel for pixel. Each page says what you should see.
//
// Hardware, pins and libraries: see TftBoard.h in this folder (same file as BLE_TftClipTest).
// No TFT? The sketch still runs on the phone alone.
//
// Controls:
//   iPhone toolbar  Prev / Next
//   BOOT button     next page (GPIO0)
//   Serial Monitor  n = next, p = previous, r = redraw this page
//
// Serial shows how long each page took and what setFont() did: fonts sent (the phone lacked them),
// fonts the phone already kept, and questions asked. Page 9 shows a cache miss and a cache hit.
// A new install sends every font once; after that, reconnecting or relaunching the app sends none.

#include <ESP32PhoneDisplay.h>
#include <transport/BleTransport.h>
#include <transport/MultiTransport.h>
#include "TftBoard.h"          // the TFT (this folder)

#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSans18pt7b.h>
#include <Fonts/FreeSans24pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansOblique12pt7b.h>
#include <Fonts/FreeMono9pt7b.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <Fonts/FreeSerif12pt7b.h>
#include <Fonts/FreeSerifBoldItalic12pt7b.h>
#include <Fonts/Org_01.h>
#include <Fonts/Picopixel.h>
#include <Fonts/TomThumb.h>
#include "CustomDigits.h"      // a made-up font: digits 0-9 only (this folder)

// ── Colours (RGB565) ──────────────────────────────────────────────────────────
#define BLACK    0x0000
#define WHITE    0xFFFF
#define RED      0xF800
#define GREEN    0x07E0
#define CYAN     0x07FF
#define YELLOW   0xFFE0
#define DKGREY   0x4208
#define LTGREY   0xC618

#define DISP_W  TftPins::width     // 320
#define DISP_H  TftPins::height    // 480

#define NEXT_BUTTON_PIN  0         // BOOT button (GPIO 0 on DevKit and S3). -1 = none.

BleTransport      ble;
MultiTransport    transport;       // phone over BLE + the TFT
ESP32PhoneDisplay display(transport);

static volatile bool    _redrawPending = true;
static volatile uint8_t _keyPending    = 0;      // '1' = Prev, '2' = Next

void pageSans();
void pageStyles();
void pageSizeAndWrap();
void pageBaseline();
void pageTiny();
void pageCustom();
void pageManyFonts();
void pageRotated();
void pageCache();

struct Page { const char *title; void (*draw)(); uint8_t rotation; };

const Page PAGES[] = {
    { "1 Sans sizes",     pageSans,         0 },
    { "2 Styles",         pageStyles,       0 },
    { "3 Size 2 + wrap",  pageSizeAndWrap,  0 },
    { "4 Baseline",       pageBaseline,     0 },
    { "5 Tiny fonts",     pageTiny,         0 },
    { "6 Custom font",    pageCustom,       0 },
    { "7 Many fonts",     pageManyFonts,    0 },
    { "8 Rotation 1",     pageRotated,      1 },
    { "9 Font cache",     pageCache,        0 },
};
const int NUM_PAGES = sizeof(PAGES) / sizeof(PAGES[0]);
int page = 0;

void drawPage();
void pollButton();
void makeBootFont();

void setup()
{
    Serial.begin(115200);
    if (!tftBegin()) Serial.println("[TFT] not ready: continuing with the phone only");
    makeBootFont();
#if NEXT_BUTTON_PIN >= 0
    pinMode(NEXT_BUTTON_PIN, INPUT_PULLUP);
#endif
    ble.setDeviceName("FontTest");
    transport.add(ble);
    transport.add(tft);
    transport.onDisplayAvailable([](bool available) { if (available) _redrawPending = true; });
    transport.onRedrawRequest([]() { _redrawPending = true; });
    transport.onKey([](uint8_t key) { _keyPending = key; });
    ble.begin();
    Serial.println("[FontTest] Advertising as 'FontTest' — connect from the iPhone app");
    Serial.println("[FontTest] n = next, p = previous, r = redraw;  BOOT = next");
}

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

// "What you should see", in the built-in font at the bottom of the screen.
void note(int line, const char *text)
{
    display.setFont(nullptr);
    display.setTextWrap(false);
    display.setTextSize(1);
    display.setTextColor(LTGREY, BLACK);
    display.setCursor(6, display.height() - 46 + line * 10);
    display.print(text);
}

// A thin red line on a baseline, so a glyph that sits too high or low shows at once.
void baseline(int y) { display.drawFastHLine(0, y, display.width(), DKGREY); }

// One line of text in a font, with its baseline marked.
void line(const GFXfont *f, int y, const char *text, uint16_t color = WHITE)
{
    baseline(y);
    display.setFont(f);
    display.setTextSize(1);
    display.setTextColor(color);
    display.setCursor(6, y);
    display.print(text);
}

void drawPage()
{
    const Page &p = PAGES[page];
    uint32_t t0 = millis();

    display.setRotation(0);
    display.begin(DISP_W, DISP_H);
    display.setTitle(p.title);
    display.setButton1("Prev");
    display.setButton2("Next");

    ESP32PhoneDisplay::FontStats before = display.fontStats();
    display.setRotation(p.rotation);
    display.fillScreen(BLACK);
    p.draw();
    display.flush();

    ESP32PhoneDisplay::FontStats now = display.fontStats();
    Serial.printf("[FontTest] page %s drawn in %lu ms: fonts sent %u (%u bytes), kept by the phone %u, "
                  "questions %u, no answer %u\n", p.title, (unsigned long)(millis() - t0),
                  (unsigned)(now.sent - before.sent), (unsigned)(now.bytes - before.bytes),
                  (unsigned)(now.kept - before.kept), (unsigned)(now.asked - before.asked),
                  (unsigned)(now.timeouts - before.timeouts));
}

// ── 1. FreeSans in four sizes ─────────────────────────────────────────────────
void pageSans()
{
    line(&FreeSans9pt7b,  30,  "FreeSans 9pt gjpqy 0123");
    line(&FreeSans12pt7b, 70,  "FreeSans 12pt gjpqy");
    line(&FreeSans18pt7b, 120, "Sans 18pt gjpqy");
    line(&FreeSans24pt7b, 185, "Sans 24 Wg");
    line(&FreeSans9pt7b,  230, "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", CYAN);
    note(0, "Each line sits on its grey baseline;");
    note(1, "descenders go below it. Phone = TFT.");
}

// ── 2. Families and styles ────────────────────────────────────────────────────
void pageStyles()
{
    line(&FreeMono9pt7b,             30,  "FreeMono 9pt  iiii WWWW");
    line(&FreeMonoBold12pt7b,        70,  "MonoBold 12 iiWW");
    line(&FreeSansBold12pt7b,        110, "SansBold 12pt Ag");
    line(&FreeSansOblique12pt7b,     150, "SansOblique 12pt Ag");
    line(&FreeSerif12pt7b,           190, "Serif 12pt Ag fi");
    line(&FreeSerifBoldItalic12pt7b, 230, "SerifBoldItalic 12 Ag", YELLOW);
    note(0, "Mono lines: i and W take equal width.");
    note(1, "Oblique and italic lean right on both.");
}

// ── 3. Text size 2 and wrapping ───────────────────────────────────────────────
void pageSizeAndWrap()
{
    baseline(40);
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(GREEN);
    display.setTextSize(2);
    display.setCursor(6, 40);
    display.print("Size 2 gy");

    display.setTextSize(1);
    display.setTextWrap(true);
    display.setTextColor(WHITE);
    display.setCursor(6, 90);
    display.print("This long line wraps at the right edge of the screen, "
                  "then carries on below; every wrapped line starts at x = 0.");

    // Background colour is ignored for GFX fonts (Adafruit_GFX does the same).
    display.setTextColor(YELLOW, RED);
    display.setCursor(6, 230);
    display.print("No red box behind me");
    note(0, "Size 2 is twice as big, same baseline.");
    note(1, "Wrap matches TFT; no red background.");
}

// ── 4. Baseline rules: println and switching to the built-in font and back ────
void pageBaseline()
{
    display.setTextWrap(false);
    display.setTextColor(WHITE);
    display.setTextSize(1);

    // Built-in font at y=20, then setFont() moves the cursor down 6 px (Adafruit rule).
    display.setFont(nullptr);
    display.setCursor(6, 20);
    display.print("Built-in at y=20 ");
    display.setFont(&FreeSans9pt7b);
    display.print("then Sans");
    baseline(26);

    // println: the next line starts yAdvance lower, at x = 0.
    display.setCursor(6, 70);
    baseline(70);
    display.println("Line one");
    display.println("Line two (x = 0)");
    display.print("Line three");

    // Back to the built-in font: the cursor moves up 6 px again.
    display.setFont(nullptr);
    display.print(" built-in");
    note(0, "Sans on line 1 sits on the y=26 line.");
    note(1, "println lines step down by 22 px.");
}

// ── 5. Tiny fonts ─────────────────────────────────────────────────────────────
void pageTiny()
{
    line(&Org_01,    30, "Org_01 tiny 0123 ABC abc");
    line(&Picopixel, 50, "Picopixel tiny 0123 ABC abc");
    line(&TomThumb,  70, "TomThumb tiny 0123 ABC abc");
    display.setTextSize(3);
    line(&TomThumb, 130, "Big Tom");
    note(0, "Three tiny fonts, then TomThumb at");
    note(1, "text size 3. Phone = TFT.");
}

// ── 6. A font that is not Adafruit's ─────────────────────────────────────────
void pageCustom()
{
    line(&CustomDigits, 60, "0123456789", GREEN);
    line(&CustomDigits, 120, "Time 12:34", YELLOW);   // only the digits exist in this font
    note(0, "Big digits from a made-up font. Line 2");
    note(1, "shows only 1234: no letters, no ':'.");
}

// ── 7. More fonts than the 8 slots (the oldest ones get sent again) ───────────
void pageManyFonts()
{
    const GFXfont *f[] = { &FreeSans9pt7b, &FreeSans12pt7b, &FreeMono9pt7b, &FreeMonoBold12pt7b,
                           &FreeSerif12pt7b, &FreeSerifBoldItalic12pt7b, &FreeSansBold12pt7b,
                           &FreeSansOblique12pt7b, &Org_01, &Picopixel, &TomThumb, &FreeSans9pt7b };
    int y = 22;
    for (const GFXfont *x : f) { line(x, y, "Slot reuse Ag"); y += 26; }
    note(0, "12 lines in 11 fonts. The last line is");
    note(1, "Sans 9pt again, sent once more.");
}

// ── 8. Rotation ───────────────────────────────────────────────────────────────
void pageRotated()
{
    line(&FreeSans12pt7b, 40, "Rotation 1, Sans 12pt");
    line(&FreeSerif12pt7b, 80, "Serif 12pt gjpqy");
    line(&CustomDigits, 140, "2026");
    note(0, "Landscape: same text as on the TFT.");
}

// ── 9. Font cache: a miss and a hit ──────────────────────────────────────────
// The app keeps every font it receives, by fingerprint, across launches. The boot font is a copy
// of CustomDigits with a few random pixels at the foot of its 9, new on every reset, so the phone
// has never seen it: the first time this page is drawn after a reset it is sent (a cache miss).

static uint8_t bootFontBits[sizeof(CustomDigitsBitmaps)];
static GFXfont bootFont;

void makeBootFont()
{
    memcpy(bootFontBits, CustomDigitsBitmaps, sizeof bootFontBits);
    bootFontBits[sizeof bootFontBits - 1] ^= (uint8_t)(esp_random() | 0x81);   // last row of the 9
    bootFont = CustomDigits;
    bootFont.bitmap = bootFontBits;
}

// Draw one line and say underneath what setFont() did for it.
void cacheLine(const GFXfont *f, int y, const char *text, const char *name)
{
    ESP32PhoneDisplay::FontStats a = display.fontStats();
    line(f, y, text);
    ESP32PhoneDisplay::FontStats b = display.fontStats();
    const char *what;
    uint16_t color;
    if (b.sent > a.sent)       { what = "sent now: the phone did not have it (miss)"; color = YELLOW; }
    else if (b.asked > a.asked) { what = "kept by the app: nothing sent (hit)";       color = GREEN; }
    else                        { what = "already on the phone since this connection"; color = LTGREY; }
    display.setFont(nullptr);
    display.setTextColor(color);
    display.setCursor(6, y + 8);
    display.printf("%s: %s", name, what);
}

void pageCache()
{
    cacheLine(&FreeSans9pt7b,   30,  "FreeSans 9pt",      "Sans 9");
    cacheLine(&FreeSerif12pt7b, 80,  "FreeSerif 12pt",    "Serif 12");
    cacheLine(&bootFont,        150, "0123456789",        "Boot font");

    ESP32PhoneDisplay::FontStats s = display.fontStats();
    display.setFont(nullptr);
    display.setTextColor(WHITE);
    display.setCursor(6, 190);
    display.printf("Since reset: %u sent (%u bytes), %u kept,\n %u questions, %u unanswered",
                   (unsigned)s.sent, (unsigned)s.bytes, (unsigned)s.kept, (unsigned)s.asked,
                   (unsigned)s.timeouts);
    note(0, "After a reset the boot font says miss.");
    note(1, "Reconnect or reopen the app, then r:");
    note(2, "all three say hit. Old app: all sent.");
}

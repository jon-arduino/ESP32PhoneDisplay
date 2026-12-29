// 4 Showcase  |  Transport: BLE + WiFi
// For: several displays at once.
//
// Multi_TouchPaint3 — one sketch, several displays at once (BLE + WiFi)
//
// Same painting sketch as WiFi_TouchPaint3, but the display goes to a
// MultiTransport that holds a BleTransport and a WiFiTransport.  Connect an
// iPhone over BLE, and (at the same time) another phone or the same one over
// WiFi: both show the same picture.  The sketch does not know how many
// displays exist; whenever ANY display becomes available it repaints, and
// the repaint goes to all of them.
//
// Things to try (stage 1 of MultiDisplayPlan.md):
//   * one display only: behaves like the single-transport examples
//   * a second display joins: both show everything (the first one redraws once)
//   * one leaves: the other keeps working; the sketch is not disturbed
//   * Serial Monitor:  b = drop the BLE link,  w = drop the WiFi link
//                      B = drop BLE and keep it away 6 s,  W = same for WiFi
//   * stall rule: a display that stops accepting data for 2 s is cut (see the
//     "[Multi] entry ... made no progress" message) and the other display
//     carries on.  A slow display that keeps draining is only throttled.
//
// Input: one display owns touch and keys.  Input from the other displays is ignored (not queued).
// After the owner has been silent for 2 s (and has no finger down), the next display to touch
// becomes the owner and its touch goes through (touch again if your first touch was ignored).
// The owner changes are printed ("[Multi] input: display N took over").  Serial: i = who owns input.
//
#include <ESP32PhoneDisplay.h>
#include <transport/BleTransport.h>
#include <transport/WiFiTransport.h>
#include <transport/MultiTransport.h>
#include <touch/RemoteTouchScreen.h>

// ── Colours (RGB565) ──────────────────────────────────────────────────────────
#define BLACK   0x0000
#define WHITE   0xFFFF
#define RED     0xF800
#define YELLOW  0xFFE0
#define GREEN   0x07E0
#define CYAN    0x07FF
#define BLUE    0x001F
#define MAGENTA 0xF81F
#define DKGREY  0x4208

// ── Layout ────────────────────────────────────────────────────────────────────
#define DISP_W       320
#define DISP_H       480
#define HEADER_H      24
#define SWATCH_H      30
#define SWATCH_W      30
#define NUM_SWATCHES   7
#define PENRADIUS      3

const uint16_t SWATCHES[] = { RED, YELLOW, GREEN, CYAN, BLUE, MAGENTA, WHITE };

// ── WiFi credentials ──────────────────────────────────────────────────────────
const char *WIFI_SSID = "YOUR_SSID";
const char *WIFI_PASS = "YOUR_PASSWORD";

// ── Test controls ─────────────────────────────────────────────────────────────
#define TEST_BUTTON_PIN  0     // Heltec WiFi LoRa 32 V3 "PRG" button.  -1 = console only.

// ── Objects ───────────────────────────────────────────────────────────────────
BleTransport      ble;
WiFiTransport     wifi(WIFI_SSID, WIFI_PASS);
MultiTransport    transport;          // the sketch talks only to this
ESP32PhoneDisplay display(transport);
RemoteTouchScreen ts(transport);

// ── The picture model ─────────────────────────────────────────────────────────
// Every dot ever painted (oldest dropped when full).  6 bytes each.
// This IS the sketch's memory of the display; the phone keeps nothing.
struct Dot { int16_t x; int16_t y; uint8_t c; };   // c = index into SWATCHES

#define MAX_DOTS 4000
static Dot      dots[MAX_DOTS];
static uint16_t dotNext  = 0;      // slot the next dot will be written to
static uint16_t dotCount = 0;      // number of valid dots (<= MAX_DOTS)

static void addDot(int16_t x, int16_t y, uint8_t c)
{
    dots[dotNext] = { x, y, c };
    dotNext = (dotNext + 1) % MAX_DOTS;
    if (dotCount < MAX_DOTS) dotCount++;
}

static void clearDots() { dotNext = 0; dotCount = 0; }

// ── State ─────────────────────────────────────────────────────────────────────
uint8_t       currentIdx    = 0;       // index into SWATCHES
volatile bool _paintPending = false;   // set by callbacks, acted on in loop()
int16_t       _lastX        = -1;
int16_t       _lastY        = -1;

// ── Forward declarations ──────────────────────────────────────────────────────
void paintAll();
void drawChrome();
void updateSelectionIndicator();
void selectColor(int16_t x);
void pollTestControls();

// ── setup() ──────────────────────────────────────────────────────────────────

void setup()
{
    Serial.begin(115200);

#if TEST_BUTTON_PIN >= 0
    pinMode(TEST_BUTTON_PIN, INPUT_PULLUP);
#endif

    // Callbacks only set flags.  They may run on a network task, so no drawing here.
    // Add the displays BEFORE their begin(); use the MultiTransport's callbacks.
    transport.add(ble);
    transport.add(wifi);

    transport.onConnected([]() {
        Serial.println("[Multi] a display connected");
        _lastX = -1;                   // never continue a stroke across a reconnect
        _lastY = -1;
    });

    transport.onDisconnected([]() {
        Serial.println("[Multi] last display disconnected");
        _lastX = -1;
        _lastY = -1;
        // Nothing else to clean up: the phone forgets everything on its own, and
        // our model (dots[]) is exactly what we want to keep.
    });

    // The phone says "display available" ~100 ms after every (re)connect, and when
    // the app returns from the background.  In every case it is blank and waiting:
    // repaint the whole session.  Repainting when it was not strictly needed is
    // harmless (BEGIN resets the phone first).
    transport.onDisplayAvailable([](bool available) {
        if (available) _paintPending = true;
    });

    ble.begin();         // advertises, waits for a phone
    wifi.begin();        // joins WiFi, starts mDNS + TCP server
    Serial.println("Waiting for a display (BLE or WiFi)...");
}

// ── loop() ───────────────────────────────────────────────────────────────────

void loop()
{
    pollTestControls();

    if (_paintPending && transport.canSend()) {
        _paintPending = false;
        paintAll();
    }

    if (!transport.canSend()) { delay(20); return; }

    // ── Drain entire touch queue (so fast strokes do not lag) ──────────────────────
    bool drew = false;

    while (ts.available()) {
        TSPoint p = ts.getQueuedPoint();

        if (p.z <= RemoteTouchScreen::MINPRESSURE) {
            _lastX = -1;
            _lastY = -1;
            continue;
        }

        if (p.x == _lastX && p.y == _lastY) continue;
        _lastX = p.x;
        _lastY = p.y;

        if (p.y >= DISP_H - SWATCH_H) {          // swatch / CLEAR row
            selectColor(p.x);
            continue;
        }

        if (p.y > HEADER_H) {                    // drawing area
            display.fillCircle(p.x, p.y, PENRADIUS, SWATCHES[currentIdx]);
            addDot(p.x, p.y, currentIdx);        // remember it for the next reconnect
            drew = true;
        }
    }

    if (drew) display.flush();
}

// ── paintAll(): draw / restore the whole session ──────────────────────────────

void paintAll()
{
    uint32_t t0 = millis();

    // Touch points still queued from before the link dropped belong to a session
    // that no longer exists.
    while (ts.available()) ts.getQueuedPoint();
    _lastX = -1;
    _lastY = -1;

    display.begin(DISP_W, DISP_H);            // phone resets, touch off
    display.setTitle("Touch Paint 3");
    display.fillScreen(BLACK);
    drawChrome();

    // Replay the strokes, oldest first.  Small batches keep each frame short.
    uint16_t start = (dotNext + MAX_DOTS - dotCount) % MAX_DOTS;
    for (uint16_t i = 0; i < dotCount; i++) {
        if (!transport.canSend()) {
            // The link dropped again mid-restore.  The phone will announce itself
            // again when it reconnects, which starts a fresh restore.
            Serial.printf("[Restore] link lost after %u of %u dots\n", i, dotCount);
            _paintPending = true;
            return;
        }
        const Dot &d = dots[(start + i) % MAX_DOTS];
        display.fillCircle(d.x, d.y, PENRADIUS, SWATCHES[d.c]);
        if ((i % 50) == 49) display.flush();
    }

    // The header and swatch row can have been overdrawn by a stroke that ended
    // there, so repaint the chrome on top of the replayed picture.
    drawChrome();

    display.flush();

    // LAST: tell the phone the display is current and touch may start.
    ts.begin(TOUCH_MODE_RESISTIVE, 16);

    Serial.printf("[Display] Ready — %u dots restored in %u ms\n",
                  dotCount, (unsigned)(millis() - t0));
}

// ── Drawing ───────────────────────────────────────────────────────────────────

void drawChrome()
{
    // Header bar
    display.fillRect(0, 0, DISP_W, HEADER_H, DKGREY);
    display.setCursor(8, 7);
    display.setTextColor(WHITE);
    display.setTextSize(1);
    display.print("Touch Paint  |  select colour below");

    // Colour swatches along the bottom
    for (int i = 0; i < NUM_SWATCHES; i++)
        display.fillRect(i * SWATCH_W, DISP_H - SWATCH_H, SWATCH_W, SWATCH_H, SWATCHES[i]);

    // CLEAR button
    display.fillRect(NUM_SWATCHES * SWATCH_W, DISP_H - SWATCH_H,
                     DISP_W - NUM_SWATCHES * SWATCH_W, SWATCH_H, WHITE);
    display.setCursor(NUM_SWATCHES * SWATCH_W + 4, DISP_H - SWATCH_H + 10);
    display.setTextColor(BLACK);
    display.setTextSize(1);
    display.print("CLR");

    updateSelectionIndicator();
}

void updateSelectionIndicator()
{
    display.fillRect(0, DISP_H - SWATCH_H - 4, DISP_W, 4, BLACK);
    display.drawRect(currentIdx * SWATCH_W, DISP_H - SWATCH_H - 4, SWATCH_W, 4,
                     SWATCHES[currentIdx]);
}

void selectColor(int16_t x)
{
    int idx = x / SWATCH_W;
    if (idx < NUM_SWATCHES) {
        currentIdx = (uint8_t)idx;
        updateSelectionIndicator();
        display.flush();
    } else {
        // CLEAR — erase canvas and forget the strokes (nothing to restore any more)
        clearDots();
        display.fillRect(0, HEADER_H, DISP_W, DISP_H - HEADER_H - SWATCH_H, BLACK);
        updateSelectionIndicator();
        display.flush();
    }
}

// ── Test controls: drop the link on demand ───────────────────────────────────

void pollTestControls()
{
    while (Serial.available()) {
        int c = Serial.read();
        if      (c == 'b') ble.dropLink(0);
        else if (c == 'B') ble.dropLink(6000);
        else if (c == 'w') wifi.dropLink(0);
        else if (c == 'W') wifi.dropLink(6000);
        else if (c == 'i') Serial.printf("[Multi] input owner: %d (-1 = free)\n", (int)transport.inputOwner());
    }

#if TEST_BUTTON_PIN >= 0
    static uint32_t downAt = 0;
    bool down = (digitalRead(TEST_BUTTON_PIN) == LOW);
    uint32_t now = millis();
    if (down && downAt == 0) {
        downAt = now ? now : 1;
    } else if (!down && downAt != 0) {
        uint32_t held = now - downAt;
        downAt = 0;
        if (held > 30) wifi.dropLink(held >= 1000 ? 6000 : 0);   // debounce, then act (WiFi)
    }
#endif
}

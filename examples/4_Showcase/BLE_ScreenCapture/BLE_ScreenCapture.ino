// 4 Showcase  |  Transport: BLE
// For: saving the phone's picture as a PNG.
//
// BLE_ScreenCapture — save what the phone shows as a PNG, for bug reports and docs
//
// Draws a sample page on the iPhone, then prints the phone's picture to Serial when you ask.
// captureScreen() reads the picture back from the phone a few rows at a time (about 4 KB of RAM,
// so no PSRAM is needed) and prints it as text lines that start with "GFXCAP".  Save the Serial
// output to a file and turn it into a PNG on your computer:
//
//     python3 extras/tools/capture2png.py log.txt --scale 2      ->  screen.png
//
// or let the script read the board directly (needs pyserial, and close the Serial Monitor first):
//
//     python3 extras/tools/capture2png.py --port /dev/ttyUSB0 --scale 2
//
// The PNG is the phone's own picture at the size given to begin() (240 x 320 here), pixel for
// pixel, before the app scales it up for the iPhone screen.  It is what a TFT of that size would
// show, which makes it the thing to attach to an issue when the phone draws something wrong.
//
// Controls:
//   iPhone toolbar  Capture = print the whole screen to Serial
//   Serial Monitor  c = whole screen, r = the 80 x 60 box in the middle, s = checksum only,
//                   d = draw the page again
//
// Needs a RemoteGFX app with pixel readback (GFX_CAP_READBACK).  With an older app the capture is
// refused at once and Serial says so.  A 240 x 320 capture is 150 KB of pixels: a few seconds
// over BLE plus about 13 s of Serial at 115200 baud.  SERIAL_BAUD 921600 makes it much faster if
// your USB serial adapter and monitor take it.

#include <ESP32PhoneDisplay.h>
#include <transport/BleTransport.h>
#include <transport/MultiTransport.h>
#include <Fonts/FreeSans9pt7b.h>

#define SERIAL_BAUD 115200
#define DISP_W      240
#define DISP_H      320

#define BLACK    0x0000
#define WHITE    0xFFFF
#define RED      0xF800
#define GREEN    0x07E0
#define BLUE     0x001F
#define CYAN     0x07FF
#define YELLOW   0xFFE0
#define ORANGE   0xFD20
#define DKGREY   0x4208

BleTransport      ble;
MultiTransport    transport;       // only the phone; MultiTransport asks it what it can do
ESP32PhoneDisplay display(transport);

static volatile bool    _drawPending = false;
static volatile uint8_t _keyPending  = 0;
static uint32_t         _shot        = 0;   // numbers the PNGs: screen-1, screen-2, ...

void drawPage();
void capture(char what);

void setup()
{
    Serial.begin(SERIAL_BAUD);
    delay(200);

    ble.setDeviceName("ScreenCapture");
    transport.add(ble);
    transport.onDisplayAvailable([](bool available) { if (available) _drawPending = true; });
    transport.onRedrawRequest([]() { _drawPending = true; });
    transport.onKey([](uint8_t key) { _keyPending = key; });
    ble.begin();

    Serial.println("[Capture] Advertising as 'ScreenCapture' — connect from the iPhone app");
    Serial.println("[Capture] c = whole screen, r = middle box, s = checksum, d = redraw");
}

void loop()
{
    while (Serial.available()) {
        char c = Serial.read();
        if (c == 'd') _drawPending = true;
        if (c == 'c' || c == 'r' || c == 's') capture(c);
    }
    if (_keyPending) { _keyPending = 0; capture('c'); }      // toolbar "Capture"

    if (_drawPending && ble.canSend()) {
        _drawPending = false;
        delay(300);                 // let the phone settle after connecting
        drawPage();
    }
    delay(20);
}

void capture(char what)
{
    if (!ble.canSend()) { Serial.println("[Capture] no phone connected"); return; }

    // Wait briefly for the phone's version answer, so an old app is reported clearly.
    uint32_t t0 = millis();
    while (!transport.entryKnown(0) && millis() - t0 < 1000) delay(10);
    if (!display.supports(GFX_CAP_READBACK)) {
        Serial.println("[Capture] this app has no pixel readback -- update RemoteGFX");
        return;
    }

    if (what == 's') {
        uint32_t crc = 0;
        if (display.readChecksum(0, 0, display.width(), display.height(), &crc))
            Serial.printf("[Capture] checksum of the whole screen: %08lX\n", (unsigned long)crc);
        return;
    }

    char label[24];
    snprintf(label, sizeof label, "%s-%lu", what == 'r' ? "box" : "screen", (unsigned long)++_shot);
    Serial.printf("[Capture] capturing %s, save this output and run capture2png.py on it\n", label);
    bool ok = (what == 'r')
            ? display.captureScreen(Serial, label, display.width() / 2 - 40, display.height() / 2 - 30, 80, 60)
            : display.captureScreen(Serial, label);
    Serial.println(ok ? "[Capture] done" : "[Capture] FAILED (see the [GFX] line above)");
}

void drawPage()
{
    display.begin(DISP_W, DISP_H);
    display.setTitle("Screen capture");
    display.clearButtons();
    display.setButton1("Capture");
    display.fillScreen(BLACK);

    // A colour bar for each primary, light to dark, so a colour fault shows in the PNG.
    const uint16_t bars[] = { RED, GREEN, BLUE, WHITE };
    for (int b = 0; b < 4; b++) {
        for (int i = 0; i < 32; i++) {
            uint16_t c = bars[b];
            uint8_t r = ((c >> 11) & 0x1F) * i / 31, g = ((c >> 5) & 0x3F) * i / 31, bl = (c & 0x1F) * i / 31;
            display.fillRect(8 + i * 7, 8 + b * 14, 7, 12, (uint16_t)((r << 11) | (g << 5) | bl));
        }
    }

    display.drawRect(0, 0, DISP_W, DISP_H, DKGREY);
    display.fillRoundRect(20, 72, 200, 60, 10, ORANGE);
    display.drawCircle(DISP_W / 2, DISP_H / 2 + 20, 40, CYAN);
    display.fillTriangle(30, 300, 90, 220, 150, 300, YELLOW);
    for (int x = 0; x < DISP_W; x += 6) display.drawLine(DISP_W / 2, DISP_H / 2 + 20, x, DISP_H - 1, BLUE);

    display.setFont(&FreeSans9pt7b);
    display.setTextColor(BLACK);
    display.setCursor(34, 108);
    display.print("Capture me");
    display.setFont(nullptr);
    display.setTextColor(WHITE, BLACK);
    display.setCursor(8, 140);
    display.print("Built-in font, 5x7");
    display.flush();
    Serial.println("[Capture] page drawn");
}

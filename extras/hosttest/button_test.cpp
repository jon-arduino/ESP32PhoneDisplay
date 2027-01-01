// Host test for setButton1() / setButton2(): what is sent for short, full and too long labels.
// On Linux it is built with the address sanitizer, which stops at a write past a buffer.

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include "ESP32PhoneDisplay.h"
#include "ESP32PhoneDisplay_Compat.h"
#include <string>

HostSerial Serial;

static int g_fail = 0;

class Recorder : public GraphicsTransport
{
public:
    std::string last;
    void send(const uint8_t *data, uint16_t len) override { last.assign((const char *)data, len); }
    bool canSend() const override { return true; }
};

template <class Display>
static void check(Display &d, Recorder &t, const char *label, const std::string &want)
{
    for (int b = 0; b < 2; b++) {
        t.last.clear();
        if (b == 0) d.setButton1(label); else d.setButton2(label);
        std::string frame = { (char)0xA5, (char)(3 + want.size()), 0, (char)GFX_CMD_ADD_BUTTON,
                              (char)(b == 0 ? BC_CMD_KEY1 : BC_CMD_KEY2), (char)want.size() };
        frame += want;
        if (t.last != frame) { g_fail++; printf("  FAIL button %d, label \"%s\"\n", b + 1, label ? label : "(null)"); }
    }
}

template <class Display>
static void checkAll(Display &d, Recorder &t)
{
    check(d, t, "Auto", "Auto");
    check(d, t, "High res", "High res");                      // exactly 8
    check(d, t, "New Game!", "New Game");                     // 9
    check(d, t, std::string(300, 'x').c_str(), "xxxxxxxx");   // longer than a length byte can say
    check(d, t, "1234567\xC3\xA9", "1234567");                // e-acute would be split: left out
    check(d, t, "123456\xC3\xA9!", "123456\xC3\xA9");         // fits exactly
    check(d, t, "", "");
    check(d, t, nullptr, "");
}

int main()
{
    Recorder t;
    ESP32PhoneDisplay d(t);
    checkAll(d, t);
    ESP32PhoneDisplay_Compat c(t, 240, 320);
    checkAll(c, t);
    printf("button_test: %s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}

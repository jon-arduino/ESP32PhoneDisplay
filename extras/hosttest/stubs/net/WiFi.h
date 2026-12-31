// Host stub of what WiFiTransport uses of the ESP32's WiFi and FreeRTOS (wifi_test.cpp).
#pragma once
#include <Arduino.h>

struct IPAddress {
    uint8_t last = 0;
    IPAddress() = default;
    IPAddress(uint8_t, uint8_t, uint8_t, uint8_t d) : last(d) {}
    String toString() const { char b[20]; snprintf(b, sizeof b, "10.0.0.%u", last); return String(b); }
};
#define WIFI_STA 1
#define WIFI_AP 2
#define WIFI_AP_STA 3
#define WL_CONNECTED 3
struct WiFiClass {
    void mode(int) {}
    void begin(const char *, const char *) {}
    int status() { return WL_CONNECTED; }
    bool isConnected() { return true; }
    IPAddress localIP() { return IPAddress(10, 0, 0, 2); }
    IPAddress softAPIP() { return IPAddress(192, 168, 4, 1); }
    bool softAP(const char *, const char *) { return true; }
    void softAPConfig(IPAddress, IPAddress, IPAddress) {}
    void disconnect(bool) {}
    static inline bool sleeping = true;          // the last setSleep(), for the tests
    void setSleep(bool on) { sleeping = on; }
};
static WiFiClass WiFi;

// The one task: the test runs one round of its loop at a time.
typedef void *TaskHandle_t;
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(ms) (ms)
struct HostTask { void (*fn)(void *) = nullptr; void *arg = nullptr; int delays = 0; };
struct HostTaskRound {};
inline HostTask hostTask;
inline void vTaskDelay(uint32_t) { if (++hostTask.delays > 1) throw HostTaskRound(); }
inline void xTaskCreatePinnedToCore(void (*fn)(void *), const char *, int, void *arg, int, TaskHandle_t *h, int)
{
    hostTask.fn = fn; hostTask.arg = arg; *h = &hostTask;
}
inline void hostTaskRound()
{
    hostTask.delays = 0;
    try { hostTask.fn(hostTask.arg); } catch (const HostTaskRound &) {}
}

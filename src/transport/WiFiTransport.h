#pragma once

#include "GfxClientTransport.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <AsyncTCP.h>
#include <functional>
#include <mutex>

#include "../Protocol.h"
#include "Pingpong.h"

// -----------------------------------------------------------------------------
//  WiFiTransport — WiFi transport for ESP32PhoneDisplay
//
//  Up to MAX_PHONES iPhones and iPads show the same picture; one more is refused.  The sketch
//  hears onConnected for the first and onDisconnected when the last one leaves.
//
//  GfxClientTransport (shared with the browser transport) has what a sketch calls, and
//  GfxClients does the work it also does for browsers: the outgoing buffer, painting a
//  display that connects from the history (all drawn since the last fillScreen(), while that
//  fits), pings, and dropping a phone that has gone silent or stopped reading.  This class
//  only moves bytes over TCP.  In a MultiTransport it shares one buffer with the others that
//  can (shareLog), and each command is written once.
//
//  flush() returns when the fastest display has been handed what was drawn, which holds a
//  sketch that flushes each frame to the speed of the link.  As for browsers, a display that
//  takes nothing for 10 s is dropped.
//
//  Nothing required in loop() — a background task sends and keeps the heartbeat.
// -----------------------------------------------------------------------------

class WiFiTransport : public GfxClientTransport
{
public:
    WiFiTransport(const char *ssid,
                  const char *password,
                  const char *mdnsHostname = "esp32-display",
                  uint16_t    tcpPort      = 9000);

    // ── SoftAP fallback ───────────────────────────────────────────────────────
    void setSoftAP(const char *apSsid,
                   const char *apPassword,
                   uint32_t    staTimeoutMs = 15000)
    {
        _apSsid       = apSsid;
        _apPassword   = apPassword;
        _staTimeoutMs = staTimeoutMs;
    }

    // Connect WiFi, start mDNS + TCP server, spawn background task.
    void begin();

    // Back-channel parser diagnostics, all phones together
    BackChannelParser::Stats bcStats() const { return _clients.parserStats(); }
    void resetBcStats()                      { _clients.resetParserStats(); }

    static constexpr int MAX_PHONES = GfxClients::MAX;
    int phoneCount() const { return _clients.count(); }

    // ── Status ────────────────────────────────────────────────────────────────
    bool isConnected() const;
    bool isInAPMode()  const { return _apMode; }

    // ── RTT statistics ────────────────────────────────────────────────────────
    uint32_t rttLast()  const { return _ping.rttLast();  }
    uint32_t rttMin()   const { return _ping.rttMin();   }
    uint32_t rttMax()   const { return _ping.rttMax();   }
    uint32_t rttAvg()   const { return _ping.rttAvg();   }
    uint32_t rttCount() const { return _ping.rttCount(); }
    void     resetRttStats()  { _ping.resetStats();      }

    // ── Configuration ─────────────────────────────────────────────────────────
    // How often to ping, and how long without a byte from the phone before it is dropped.
    void setHeartbeat(uint32_t pingIntervalMs, uint32_t pongTimeoutMs)
    {
        _clients.setHeartbeat(pingIntervalMs, pongTimeoutMs);
        _ping.setInterval(pingIntervalMs);
        _ping.setTimeout(pongTimeoutMs);
    }

    // Set device name used for mDNS hostname. Default: "esp32-display".
    // Call before begin(). For multi-device setups, use a unique name per
    // device — e.g. append a device ID so users can tell them apart.
    // Note: SoftAP SSID is set separately via setSoftAP().
    void setDeviceName(const char* name) { _deviceName = name; }

    // ── Callbacks (the others are GfxClientTransport's) ───────────────────────
    void onFirstPong(std::function<void()> cb)    { _ping.onFirstPong(cb); }
    void onRtt      (std::function<void(uint32_t)> cb) { _ping.onRtt(cb); }

    // ── SoftAP switch ─────────────────────────────────────────────────────────
    void switchToSoftAP();

private:
    // ── Credentials ───────────────────────────────────────────────────────────
    const char *_ssid;
    const char *_password;
    const char *_mdnsHostname;
    std::string  _deviceName;
    uint16_t    _tcpPort;

    const char *_apSsid       = nullptr;
    const char *_apPassword   = nullptr;
    uint32_t    _staTimeoutMs = 15000;
    bool        _apMode       = false;

    // ── GfxClientTransport ────────────────────────────────────────────────────
    GfxDisplayType displayType() const override { return GfxDisplayType::WiFi; }
    void applyPowerSave() override
    {
        if (!WiFi.isConnected()) return;   // STA only; applied again on (re)connect
        WiFi.setSleep(mayModemSleep());
    }

    // ── TCP ───────────────────────────────────────────────────────────────────
    AsyncServer *_server = nullptr;
    struct Phone {
        AsyncClient *volatile socket = nullptr;  // nullptr = place free
        uint32_t id = 0;                         // what _clients knows it as
    };
    Phone        _phone[MAX_PHONES];
    AsyncClient *socketOf(uint32_t id) const;
    int          placeOf(const AsyncClient *socket) const;
    // Held while a socket is used, and before it is deleted.  Recursive: close() may call
    // the disconnect handler at once, on the same task.
    std::recursive_mutex _io;

    // GfxClientLink
    bool ready(uint32_t id) override;
    bool write(uint32_t id, const uint8_t *data, size_t len) override;
    void close(uint32_t id) override;

    // ── Ping/pong ─────────────────────────────────────────────────────────────
    PingPong _ping;

    // ── Background task ───────────────────────────────────────────────────────
    TaskHandle_t _taskHandle = nullptr;
    static void  taskFunc(void *arg);
    void         runTask();
    void         spawnTask();

    // ── Private helpers ───────────────────────────────────────────────────────
    void startMDNS();
    void startTCPServer();
    void startSoftAP();
    void onClientConnected(AsyncClient *client);
    void gone(AsyncClient *client);              // a connection ended
};
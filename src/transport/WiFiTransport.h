#pragma once

#include "GfxRadio.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <AsyncTCP.h>
#include <freertos/semphr.h>
#include <vector>
#include <functional>

#include "../GraphicsTransport.h"
#include "../GraphicsProtocol.h"
#include "../Protocol.h"
#include "../BackChannelParser.h"
#include "../GfxSoloDisplay.h"
#include "Pingpong.h"

// -----------------------------------------------------------------------------
//  WiFiTransport — WiFi transport for ESP32PhoneDisplay
//
//  Architecture:
//    send()  — accumulates GFX bytes into _txBuf under _writeMutex.
//              Takes mutex with portMAX_DELAY — suspends properly, IDLE runs.
//    flush() — drains _txBuf to TCP under _writeMutex.
//    Background task (core 0, priority 1):
//              Sleeps 10ms each cycle — IDLE0 always gets CPU time.
//              Takes _writeMutex with zero timeout (never blocks loop()).
//              Sends ping when due, auto-flushes when bytes sit idle >100ms.
//
//  _client->write() is only called while _writeMutex is held — serialises
//  all TCP writes, prevents concurrent access to AsyncTCP internals.
//
//  Nothing required in loop() — task manages heartbeat and auto-flush.
// -----------------------------------------------------------------------------

class WiFiTransport : public GraphicsTransport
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

    // ── GraphicsTransport interface ───────────────────────────────────────────
    bool canSend() const override;
    void send(const uint8_t *data, uint16_t len) override;
    void flush() override;
    void reset() override;

    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) override
    {
        _bc.onTouch(cb);
    }

    // Back-channel parser diagnostics
    BackChannelParser::Stats bcStats() const { return _bc.getStats(); }
    void resetBcStats()                      { _bc.resetStats(); }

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
    void setHeartbeat(uint32_t pingIntervalMs, uint32_t pongTimeoutMs)
    {
        _ping.setInterval(pingIntervalMs);
        _ping.setTimeout(pongTimeoutMs);
    }

    // WiFi power saving. Default: modem sleep while NO phone is connected,
    // radio fully awake while a phone IS connected (inbound packets such as
    // pongs and touch events are otherwise delayed 100-300 ms by the AP).
    //   setPowerSave(true)   idle = sleep, connected = awake   (default)
    //   setPowerSave(false)  always awake
    //   setPowerSaveWhileConnected(true)  also sleep while connected (battery,
    //                        accepts laggy touch / late pings)
    // Can be called before or after begin().
    void setPowerSave(bool enable)
    {
        _powerSave = enable;
        applyPowerSave();
    }
    void setPowerSaveWhileConnected(bool enable)
    {
        _sleepWhileConnected = enable;
        applyPowerSave();
    }

    // Set device name used for mDNS hostname. Default: "esp32-display".
    // Call before begin(). For multi-device setups, use a unique name per
    // device — e.g. append a device ID so users can tell them apart.
    // Note: SoftAP SSID is set separately via setSoftAP().
    void setDeviceName(const char* name) { _deviceName = name; }

    // ── Callbacks ─────────────────────────────────────────────────────────────
    void onConnected   (std::function<void()> cb) override { _onConnected    = cb; }
    void onDisconnected(std::function<void()> cb) override { _onDisconnected = cb; }
    uint32_t linkEpoch() const override { return _linkEpoch; }   // +1 per connection
    void onFirstPong   (std::function<void()> cb)         { _ping.onFirstPong(cb); }
    void onRtt         (std::function<void(uint32_t)> cb) { _ping.onRtt(cb); }
    void onKey          (std::function<void(uint8_t)> cb) override { _bc.onKey(cb); }
    void onRedrawRequest(std::function<void()> cb) override { _bc.onRedrawRequest(cb); }
    void onDisplayAvailable(std::function<void(bool)> cb) override { _solo.onAvailable = cb; }
    void onVersion(std::function<void(uint8_t, uint8_t, uint32_t)> cb) override { _solo.onVersion = cb; }
    uint8_t displays(GfxDisplayInfo *list, uint8_t max) override { return _solo.list(list, max, canSend()); }
    void onPixelReply(PixelReplyFn cb) override {
        _bc.onPixelReply([cb](uint8_t cmd, const uint8_t *p, size_t n) { if (cb) cb(0, cmd, p, n); });
    }

    void onFontReply(FontReplyFn cb) override {
        _bc.onFontReply([cb](const uint8_t *p, size_t n) { if (cb) cb(0, p, n); });
    }
    uint32_t replySources() const override { return canSend() ? 1u : 0u; }   // one phone, source 0

    // ── SoftAP switch ─────────────────────────────────────────────────────────
    void switchToSoftAP();

    // TEST AID: drop the current connection from the ESP side, so the phone sees
    // an unexpected drop and runs its auto-reconnect.
    // holdOffMs == 0 : the phone reconnects at its next retry (about 2 s).
    // holdOffMs  > 0 : for that long, every new connection is accepted and closed at
    //                  once (the TCP server keeps listening), so the phone cannot
    //                  stay connected -- like being out of range and back.
    //                  (The server is NOT stopped and restarted: lwIP refuses to
    //                  re-bind the port while the old connection lingers in
    //                  TIME_WAIT, which would leave the ESP deaf until reboot.)
    void dropLink(uint32_t holdOffMs = 0);

    // MultiTransport hooks: free room in the TX buffer (never blocks for long),
    // and closing the current client so the phone reconnects.
    size_t txSpace() const override;
    void   disconnectClient() override { dropClient("disconnectClient"); }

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
    bool        _powerSave     = true;   // modem sleep while idle (no phone connected)
    bool        _sleepWhileConnected = false; // keep modem sleep even with a phone connected
    void applyPowerSave()
    {
        if (!WiFi.isConnected()) return;   // STA only; applied again on (re)connect
        bool sleep = _powerSave && (!_client || _sleepWhileConnected);
        if (!sleep && gfxBluetoothActive()) {
            // WiFi and BLE share the radio: ESP-IDF aborts if modem sleep is off while BLE is on.
            static bool told = false;
            if (!told) { told = true; Serial.println("[WiFi] BLE is active: keeping WiFi modem sleep on (required by ESP-IDF)"); }
            sleep = true;
        }
        WiFi.setSleep(sleep);
    }

    // ── TCP ───────────────────────────────────────────────────────────────────
    volatile bool     _holdOff        = false;   // dropLink(): refuse connections until...
    volatile uint32_t _holdOffUntilMs = 0;       // ...this millis() deadline
    volatile uint32_t _linkEpoch      = 0;       // linkEpoch(): bumped on every client connect

    AsyncServer *_server = nullptr;
    AsyncClient *_client = nullptr;

    // ── TX buffer ─────────────────────────────────────────────────────────────
    // Accumulates GFX bytes between flush() calls.
    // Protected by _writeMutex — send() and flush() both hold it.
    // Task holds zero-timeout take — never blocks loop().
    static constexpr size_t TX_BUF_RESERVE = 4096;
    static_assert(TX_BUF_RESERVE >= GFX_MAX_FRAME_BYTES, "a maximum-size frame must fit the WiFi buffer");

    std::vector<uint8_t> _txBuf;

    volatile size_t      _flushSent = 0;   // bytes of _txBuf already pushed to TCP by the flush in progress
    uint32_t             _lastSendMs  = 0;  // last send() call time
    uint32_t             _lastFlushMs = 0;  // last flush time (auto-flush reference)
    SemaphoreHandle_t    _writeMutex = nullptr;

    // ── Ping/pong ─────────────────────────────────────────────────────────────
    PingPong _ping;

    // ── Callbacks ─────────────────────────────────────────────────────────────
    std::function<void()> _onConnected;
    std::function<void()> _onDisconnected;
    BackChannelParser     _bc;
    GfxSoloDisplay _solo;

    // ── Background task ───────────────────────────────────────────────────────
    TaskHandle_t _taskHandle = nullptr;
    static void  taskFunc(void *arg);
    void         runTask();
    void         flushLocked();    // caller must hold _writeMutex
    void         sendPingLocked(); // caller must hold _writeMutex
    void         spawnTask();

    // ── Private helpers ───────────────────────────────────────────────────────
    void startMDNS();
    void startTCPServer();
    void startSoftAP();
    void onClientConnected(AsyncClient *client);
    void dropClient(const char *reason);
};
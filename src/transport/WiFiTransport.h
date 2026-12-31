#pragma once

#include "GfxRadio.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <AsyncTCP.h>
#include <functional>
#include <mutex>

#include "../GraphicsTransport.h"
#include "../GraphicsProtocol.h"
#include "../Protocol.h"
#include "../GfxClients.h"
#include "Pingpong.h"

// -----------------------------------------------------------------------------
//  WiFiTransport — WiFi transport for ESP32PhoneDisplay
//
//  Up to MAX_PHONES iPhones and iPads show the same picture; one more is refused.  The sketch
//  hears onConnected for the first and onDisconnected when the last one leaves.
//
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

class WiFiTransport : public GraphicsTransport, private GfxClientLink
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

    // Size of the buffer between the sketch and the phone, at least 4 KB.  Default: 8 KB, or
    // 16 KB on a board with PSRAM.  Call before begin().  In a MultiTransport the first
    // transport to begin() sets the size of the shared one.
    void setBufferSize(size_t bytes) { _bufferSize = bytes; }

    // ── GraphicsTransport interface ───────────────────────────────────────────
    bool canSend() const override;
    void send(const uint8_t *data, uint16_t len) override;
    void flush() override;
    void reset() override;
    bool keepsHistory() const override { return true; }   // records with no phone, to paint the next
    bool shareLog(const std::shared_ptr<GfxLog> &log) override { return _clients.share(log); }

    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) override { _clients.onTouch(cb); }

    // Back-channel parser diagnostics, all phones together
    BackChannelParser::Stats bcStats() const { return _clients.parserStats(); }
    void resetBcStats()                      { _clients.resetParserStats(); }

    static constexpr int MAX_PHONES = GfxClients::MAX;
    int phoneCount() const { return _clients.count(); }
    // One phone at a time has touch and keys: it keeps them until it has been idle this long.
    // 0 = take input from all of them.
    void setInputIdleMs(uint32_t ms) { _clients.setInputIdleMs(ms); }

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
    void onConnected   (std::function<void()> cb) override { _clients.onConnected(cb); }
    void onDisconnected(std::function<void()> cb) override { _clients.onDisconnected(cb); }
    uint32_t linkEpoch() const override { return _clients.linkEpoch(); }   // +1 when fonts must be sent again
    void onFirstPong   (std::function<void()> cb)         { _ping.onFirstPong(cb); }
    void onRtt         (std::function<void(uint32_t)> cb) { _ping.onRtt(cb); }
    void onKey          (std::function<void(uint8_t)> cb) override { _clients.onKey(cb); }
    void onRedrawRequest(std::function<void()> cb) override { _clients.onRedrawRequest(cb); }
    void onDisplayAvailable(std::function<void(bool)> cb) override { _clients.onDisplayAvailable(cb); }
    void onVersion(std::function<void(uint8_t, uint8_t, uint32_t)> cb) override { _clients.onVersion(cb); }
    uint8_t displays(GfxDisplayInfo *list, uint8_t max) override { return _clients.displays(list, max, GfxDisplayType::WiFi); }
    void setReader(uint32_t id) override { _clients.setReader(id); }
    void onPixelReply(PixelReplyFn cb) override { _clients.onPixelReply(cb); }
    void onFontReply(FontReplyFn cb) override { _clients.onFontReply(cb); }
    uint32_t replySources() const override { return canSend() ? 1u : 0u; }   // the phones answer as one, source 0

    // ── SoftAP switch ─────────────────────────────────────────────────────────
    void switchToSoftAP();

    // TEST AID: drop the connections from the ESP side, so the phone sees
    // an unexpected drop and runs its auto-reconnect.
    // holdOffMs == 0 : the phone reconnects at its next retry (about 2 s).
    // holdOffMs  > 0 : for that long, every new connection is accepted and closed at
    //                  once (the TCP server keeps listening), so the phone cannot
    //                  stay connected -- like being out of range and back.
    //                  (The server is NOT stopped and restarted: lwIP refuses to
    //                  re-bind the port while the old connection lingers in
    //                  TIME_WAIT, which would leave the ESP deaf until reboot.)
    void dropLink(uint32_t holdOffMs = 0);

    // MultiTransport hooks: free room in the TX buffer (never blocks),
    // and closing the current client so the phone reconnects.
    size_t txSpace() const override;
    void   disconnectClient() override { _clients.closeSlowest("disconnectClient"); }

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
        bool sleep = _powerSave && (!canSend() || _sleepWhileConnected);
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

    static constexpr size_t SMALL_TX = 8192;     // default buffer size without PSRAM
    static constexpr size_t MAX_TX   = 16384;    // ...and with it
    size_t     _bufferSize = 0;                  // 0 = the default for the board
    GfxClients _clients{*this, "[WiFi]"};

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
#pragma once

#include <Arduino.h>
#include <functional>
#include <NimBLEDevice.h>
#include <freertos/semphr.h>
#include <freertos/stream_buffer.h>
#include "../Protocol.h"
#include "../GraphicsTransport.h"
#include "../BackChannelParser.h"
#include "../GfxSoloDisplay.h"

// Nordic UART Service UUIDs
static const char *SERVICE_UUID           = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
static const char *TX_CHARACTERISTIC_UUID = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";
static const char *RX_CHARACTERISTIC_UUID = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";

class BleTransport : public GraphicsTransport
{
public:
    BleTransport();

    void begin();
    void startAdvertising();

    // TEST AID: drop the current connection from the ESP side, so the phone sees
    // an unexpected drop and runs its auto-reconnect.
    // holdOffMs == 0 : advertising restarts at once, the phone reconnects immediately.
    // holdOffMs  > 0 : advertising stays off that long (phone shows "reconnecting"),
    //                  like walking out of range and back.
    void dropLink(uint32_t holdOffMs = 0);
    void stop();   // kills drain task — call before NimBLEDevice::deinit()

    // ── Connection interval ───────────────────────────────────────────────────
    // Set before begin() — applied automatically when iPhone connects.
    // minMs/maxMs in milliseconds. BLE step size is 1.25ms.
    // iOS minimum: 15ms. Shorter = more responsive but more power.
    // Default: iOS-negotiated (~25ms).
    // Set device name used for BLE advertising. Default: "ESP32-Display".
    // Call before begin(). For multi-device setups, use a unique name per
    // device — e.g. append a device ID so users can tell them apart.
    void setDeviceName(const char* name) { _deviceName = name; }

    void setConnectionInterval(uint16_t minMs, uint16_t maxMs)
    {
        _connIntervalMin = (uint16_t)(minMs / 1.25f);
        _connIntervalMax = (uint16_t)(maxMs / 1.25f);
    }

    // Returns the actual negotiated connection interval in ms (0 if not yet known)
    float connIntervalMs() const { return _connIntervalNegotiatedMs; }

    // Callback fired when iOS accepts or changes the connection interval
    void onConnInterval(std::function<void(float intervalMs)> cb) { _onConnInterval = cb; }

    // Call on active connection to renegotiate interval immediately.
    void updateConnectionInterval(uint16_t minMs, uint16_t maxMs);

    bool     canSend() const;
    uint16_t effectiveChunkSize() const;

    // Send bytes — writes to stream buffer.
    // 0 = non-blocking (drop immediately if full).
    // portMAX_DELAY = block forever (stall caller until BLE drains).
    // Default: 500ms — matches roughly 2 BLE connection intervals of backlog,
    // after which the link is probably lost and dropping is better than stalling.
    void send(const uint8_t *data, uint16_t len) override;

    // Configure how long sendBytes() waits when the TX buffer is full.
    // Call before begin(). Default is 500ms.

    // No-op — kept so call sites in main.cpp compile without change.
    void update() {}

    // Flush — wakes drain task immediately rather than waiting up to 5ms.
    // Useful to force a clean packet boundary at end of a frame.
    void flush() override
    {
        if (_drainTaskHandle)
            xTaskNotifyGive(_drainTaskHandle);
    }

    // Callbacks
    void onKey(std::function<void(uint8_t)> cb) override            { _bc.onKey(cb);   }
    void onRedrawRequest(std::function<void()> cb) override          { _bc.onRedrawRequest(cb); }
    void onDisplayAvailable(std::function<void(bool)> cb) override   { _solo.onAvailable = cb; }
    void onVersion(std::function<void(uint8_t, uint8_t, uint32_t)> cb) override { _solo.onVersion = cb; }
    uint8_t displays(GfxDisplayInfo *list, uint8_t max) override { return _solo.list(list, max, canSend()); }
    void onPixelReply(PixelReplyFn cb) override {
        _bc.onPixelReply([cb](uint8_t cmd, const uint8_t *p, size_t n) { if (cb) cb(0, cmd, p, n); });
    }
    void onFontReply(FontReplyFn cb) override {
        _bc.onFontReply([cb](const uint8_t *p, size_t n) { if (cb) cb(0, p, n); });
    }
    uint32_t replySources() const override { return canSend() ? 1u : 0u; }   // one phone, source 0
    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) override { _bc.onTouch(cb); }
    void onConnected   (std::function<void()> cb) override { _onConnected    = cb; }
    void onDisconnected(std::function<void()> cb) override { _onDisconnected = cb; }
    uint32_t linkEpoch() const override { return _linkEpoch; }   // +1 per connection

    // MultiTransport hooks: free room in the TX stream buffer, and a drop of
    // the current link (advertising restarts at once; the phone reconnects).
    size_t txSpace() const override
    {
        return _txStream ? xStreamBufferSpacesAvailable(_txStream) : 0;
    }
    void disconnectClient() override { dropLink(0); }

    // Back-channel parser diagnostics
    BackChannelParser::Stats bcStats() const { return _bc.getStats(); }
    void resetBcStats()                      { _bc.resetStats(); }


private:
    friend class ServerCB;
    friend class TxCharCB;
    friend class RxCharCB;
    friend void connUpdateTask(void*);

    std::string           _deviceName = "ESP32-Display";
    NimBLEServer         *pServer  = nullptr;
    NimBLECharacteristic *pTxChar  = nullptr;
    NimBLECharacteristic *pRxChar  = nullptr;
    uint16_t              _connHandle      = BLE_HS_CONN_HANDLE_NONE;
    uint16_t              _connIntervalMin          = 0;   // 0 = let iOS negotiate
    uint16_t              _connIntervalMax          = 0;
    float                 _connIntervalNegotiatedMs = 0;   // actual negotiated interval
    std::function<void(float)> _onConnInterval;
    TaskHandle_t          _connUpdateTaskHandle     = nullptr;

    bool     _connected        = false;
    bool     _notifySubscribed = false;
    uint16_t _mtu              = 23;

    volatile uint32_t _advHoldOffMs = 0;   // dropLink(): delay before advertising restarts
    volatile bool _cccdNotify     = false;
    volatile bool _cccdIndicate   = false;
    volatile int  _lastStatusCode = 0;
    volatile uint32_t _linkEpoch  = 0;     // linkEpoch(): bumped when a phone subscribes

    // ── TX stream buffer ──────────────────────────────────────────────────────
    // Single producer (sendBytes), single consumer (drain task).
    // xStreamBuffer is safe for this pattern without a mutex.
    static constexpr size_t TX_STREAM_BUF_SIZE = 8192;  // absorbs burst writes
    StreamBufferHandle_t _txStream = nullptr;

    // onStatus semaphore — given by NimBLE when packet is queued to controller.
    // Drain task takes this before sending next chunk — natural flow control.
    SemaphoreHandle_t _txDone = nullptr;

    // Drain task handle — stored so we can notify it on disconnect
    TaskHandle_t _drainTaskHandle = nullptr;

    // How long sendBytes() blocks when TX stream buffer is full.

    BackChannelParser _bc;
    GfxSoloDisplay _solo;
    std::function<void()> _onConnected;
    std::function<void()> _onDisconnected;

    // ── Drain task ────────────────────────────────────────────────────────────
    static void drainTaskFunc(void *arg);
    void        runDrainLoop();

    // ── NimBLE callbacks ──────────────────────────────────────────────────────
    class ServerCB : public NimBLEServerCallbacks {
    public:
        explicit ServerCB(BleTransport *o) : _owner(o) {}
        void onConnect(NimBLEServer*, NimBLEConnInfo&) override;
        void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override;
        void onConnParamsUpdate(NimBLEConnInfo&) override;
        void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override;
    private:
        BleTransport *_owner;
    };

    class TxCharCB : public NimBLECharacteristicCallbacks {
    public:
        explicit TxCharCB(BleTransport *o) : _owner(o) {}
        void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo&, uint16_t) override;
        void onStatus(NimBLECharacteristic*, int) override;
    private:
        BleTransport *_owner;
    };

    class RxCharCB : public NimBLECharacteristicCallbacks {
    public:
        explicit RxCharCB(BleTransport *o) : _owner(o) {}
        void onWrite(NimBLECharacteristic*, NimBLEConnInfo&) override;
    private:
        BleTransport *_owner;
    };
};
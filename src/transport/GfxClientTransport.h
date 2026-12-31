#pragma once
// -----------------------------------------------------------------------------
//  GfxClientTransport — what every transport with several displays has in common.
//
//  WiFiTransport (phones over TCP) and WebTransport (browsers, ESP32WebDisplay) are
//  built on it.  GfxClients does the work: the outgoing buffer, painting a display that
//  connects, pings, input and dropping one that stops.  This class is the sketch's and
//  MultiTransport's side of that.  A transport adds its network code:
//    GfxClientLink: ready(), write(), close()
//    displayType(), applyPowerSave()
// -----------------------------------------------------------------------------
#include <Arduino.h>
#include <functional>
#include <memory>
#include "GfxRadio.h"
#include "../GraphicsTransport.h"
#include "../GraphicsProtocol.h"
#include "../GfxClients.h"

class GfxClientTransport : public GraphicsTransport, private GfxClientLink
{
public:
    // Size of the buffer between the sketch and the displays, at least 4 KB (the largest
    // frame).  Default: 8 KB, or 16 KB on a board with PSRAM.  Larger covers
    // longer breaks and keeps more history for a display that joins; smaller saves RAM.  In a
    // MultiTransport the first transport to begin() sets the size of the shared one.  Call
    // before begin().
    void setBufferSize(size_t bytes) { _bufferSize = bytes; }

    // One display at a time has touch and keys: it keeps them until it has been idle this long.
    // 0 = take input from all of them.
    void setInputIdleMs(uint32_t ms) { _clients.setInputIdleMs(ms); }

    // ── Power saving ──────────────────────────────────────────────────────────
    // Default: modem sleep while nothing is connected, radio awake while something is
    // (inbound pongs and touch are otherwise delayed 100-300 ms by the access point).
    //   setPowerSave(false)               always awake
    //   setPowerSaveWhileConnected(true)  also sleep while connected (battery; laggy)
    void setPowerSave(bool enable)               { _powerSave = enable; applyPowerSave(); }
    void setPowerSaveWhileConnected(bool enable) { _sleepWhileConnected = enable; applyPowerSave(); }

    // TEST AID: close the connections now.  With holdOffMs > 0 also close every new one for
    // that long, so the display cannot stay connected -- like being out of range and back.
    void dropLink(uint32_t holdOffMs = 0)
    {
        Serial.printf("%s TEST: dropping link (refusing connections for %u ms)\n", _tag, (unsigned)holdOffMs);
        if (holdOffMs > 0) { _holdOffUntilMs = millis() + holdOffMs; _holdOff = true; }
        else _holdOff = false;
        _clients.closeAll("test dropLink");
    }

    // ── GraphicsTransport ─────────────────────────────────────────────────────
    bool canSend() const override { return _clients.connected(); }
    // One whole frame per call.  Waits only while the buffer is full.  Recorded even with
    // nothing connected, to paint the next display.
    void send(const uint8_t *data, uint16_t len) override { if (data && len) _clients.send(data, len); }
    // Returns when the fastest display has been handed what was drawn (not: has drawn it); a
    // display that takes nothing for 10 s is dropped.  Inside a callback it does not wait.
    void flush() override { _clients.flushWait(); }
    void reset() override { _clients.clear(); }
    bool keepsHistory() const override { return true; }
    bool shareLog(const std::shared_ptr<GfxLog> &log) override { return _clients.share(log); }

    // Free room in the buffer (never waits), and closing whoever is furthest behind.
    size_t txSpace() const override  { return _clients.txSpace(); }
    void   disconnectClient() override { _clients.closeSlowest("disconnectClient"); }

    void onTouch(std::function<void(uint8_t, int16_t, int16_t, uint8_t)> cb) override { _clients.onTouch(cb); }
    void onConnected(std::function<void()> cb) override             { _clients.onConnected(cb); }
    void onDisconnected(std::function<void()> cb) override          { _clients.onDisconnected(cb); }
    void onKey(std::function<void(uint8_t)> cb) override            { _clients.onKey(cb); }
    void onRedrawRequest(std::function<void()> cb) override         { _clients.onRedrawRequest(cb); }
    void onDisplayAvailable(std::function<void(bool)> cb) override  { _clients.onDisplayAvailable(cb); }
    void onVersion(std::function<void(uint8_t, uint8_t, uint32_t)> cb) override { _clients.onVersion(cb); }
    // Each display is listed by its IP address; readback asks one of them.
    uint8_t  displays(GfxDisplayInfo *list, uint8_t max) override   { return _clients.displays(list, max, displayType()); }
    void     setReader(uint32_t id) override                        { _clients.setReader(id); }
    void     onPixelReply(PixelReplyFn cb) override                 { _clients.onPixelReply(cb); }
    void     onFontReply(FontReplyFn cb) override                   { _clients.onFontReply(cb); }
    uint32_t replySources() const override { return _clients.connected() ? 1u : 0u; }   // they answer as one, source 0
    uint32_t linkEpoch() const override    { return _clients.linkEpoch(); }             // +1 when fonts must be sent again

protected:
    static constexpr size_t BUFFER_SIZE       = 8192;    // default without PSRAM
    static constexpr size_t BUFFER_SIZE_PSRAM = 16384;   // ...and with it

    // tag starts the log lines, e.g. "[Web]".
    explicit GfxClientTransport(const char *tag) : _clients(*this, tag), _tag(tag) {}

    virtual GfxDisplayType displayType() const = 0;
    virtual void applyPowerSave() = 0;           // when it applies differs between transports

    // Call from begin().
    void beginBuffer()
    {
        static_assert(BUFFER_SIZE_PSRAM >= GFX_MAX_FRAME_BYTES, "a maximum-size frame must fit the transmit buffer");
        size_t size = _bufferSize;
        if (!size) size = psramFound() ? size_t(BUFFER_SIZE_PSRAM) : size_t(BUFFER_SIZE);
        if (!_clients.begin(size)) Serial.printf("%s not enough memory for the transmit buffer\n", _tag);
        else if (_clients.capacity() < size) Serial.printf("%s transmit buffer is %u bytes, not the %u asked for\n", _tag, (unsigned)_clients.capacity(), (unsigned)size);
    }

    // For applyPowerSave(): may the radio sleep now?
    bool mayModemSleep() const
    {
        if (_powerSave && (!_clients.connected() || _sleepWhileConnected)) return true;
        if (!gfxBluetoothActive()) return false;
        // WiFi and BLE share the radio: ESP-IDF aborts if modem sleep is off while BLE is on.
        if (!_toldBle) { _toldBle = true; Serial.printf("%s BLE is active: keeping WiFi modem sleep on (required by ESP-IDF)\n", _tag); }
        return true;
    }

    // For a new connection: how much of dropLink()'s hold-off is left, 0 when it may stay.
    uint32_t holdOffLeftMs()
    {
        if (!_holdOff) return 0;
        const int32_t left = (int32_t)(_holdOffUntilMs - millis());
        if (left > 0) return (uint32_t)left;
        _holdOff = false;
        return 0;
    }

    bool powerSave() const { return _powerSave; }

    GfxClients _clients;                          // the displays: shared buffer, join paint, input

private:
    const char       *_tag;
    size_t            _bufferSize = 0;            // 0 = the default for the board
    bool              _powerSave = true, _sleepWhileConnected = false;
    mutable bool      _toldBle = false;
    volatile bool     _holdOff = false;           // dropLink(): refuse connections until...
    volatile uint32_t _holdOffUntilMs = 0;        // ...this millis() deadline
};

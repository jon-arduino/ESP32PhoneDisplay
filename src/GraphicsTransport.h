#pragma once

#include <Arduino.h>
#include <functional>
#include <memory>
#include "GfxDisplays.h"
#include "Protocol.h"

class GfxLog;         // GfxLog.h: the buffer several transports can share, see shareLog()
class Adafruit_GFX;   // a real display (TFT) attached next to the remote displays, see localDisplay()

// -----------------------------------------------------------------------------
//  GraphicsTransport — abstract base class for all display transports
//
//  Implement this to use any wireless or wired channel with ESP32PhoneDisplay.
//  The library ships with BleTransport and WiFiTransport. For custom channels
//  (LoRa, serial, USB CDC, etc.) subclass this and pass it to ESP32PhoneDisplay.
//
//  Threading:
//    send() may be called from loop() or any FreeRTOS task. Implementations
//    must be thread-safe if the underlying channel requires it.
//
//  Usage:
//    class MyTransport : public GraphicsTransport {
//    public:
//        void  send(const uint8_t* data, uint16_t len) override { ... }
//        bool  canSend() const override { return connected; }
//    };
// -----------------------------------------------------------------------------
class GraphicsTransport
{
public:
    virtual ~GraphicsTransport() = default;

    // Send raw bytes. Called for every encoded GFX command.
    // Implementations should buffer internally if needed — callers assume
    // send() returns quickly and do not retry on failure.
    virtual void send(const uint8_t *data, uint16_t len) = 0;

    // True when the transport records frames even while canSend() is false, to paint a display
    // that joins later.  MultiTransport then hands it every frame.
    virtual bool keepsHistory() const { return false; }

    // Read the outgoing frames from this log instead of getting them through send().  MultiTransport
    // offers its log to every transport added to it, and writes each frame to it once for all
    // that accept.  send() is then only called with read requests.  A transport that accepts
    // must read the log until the log is let go (GfxClients::share does it all).  Default: no.
    virtual bool shareLog(const std::shared_ptr<GfxLog> &log) { (void)log; return false; }

    // Returns true when the transport is ready to accept data.
    // ESP32PhoneDisplay checks this before sending — if false, commands
    // are silently dropped. Implementations should return false when
    // not connected, before first client connection, etc.
    virtual bool canSend() const = 0;

    // Optional: flush any internally buffered data.
    // Called at explicit frame boundaries (ESP32PhoneDisplay::flush()).
    // No-op by default — only needed if your implementation buffers.
    virtual void flush() {}

    // Optional: discard any buffered bytes without sending.
    // Called on reconnect to clear stale data.
    virtual void reset() {}

    // Optional: register a callback for touch events from the iPhone.
    // cmd: BC_CMD_TOUCH_DOWN (0x10), TOUCH_MOVE (0x11), or TOUCH_UP (0x12)
    // x, y: virtual display coordinates (little-endian, pre-mapped to pixels)
    // z: BC_TOUCH_Z_CONTACT (128) on DOWN/MOVE, BC_TOUCH_Z_NONE (0) on UP
    //
    // Called from the BLE or WiFi receive task — not from loop().
    // Default implementation is a no-op for transports that don't support
    // back-channel touch. RemoteTouchScreen calls this in begin().
    virtual void onTouch(std::function<void(uint8_t cmd,
                                            int16_t x,
                                            int16_t y,
                                            uint8_t z)> cb) {}

    // ── Events (optional, additive) ───────────────────────────────────────────
    // These used to exist only on the concrete transports (BleTransport,
    // WiFiTransport).  They are on the base so MultiTransport can drive any
    // transport through the interface.  Defaults do nothing, so custom
    // transports written before this change compile and behave as before.
    // Callbacks run in the transport's receive task, not in loop(): set a flag
    // there and draw in loop().
    virtual void onConnected      (std::function<void()> cb)        {}
    virtual void onDisconnected   (std::function<void()> cb)        {}
    virtual void onKey            (std::function<void(uint8_t)> cb) {}
    virtual void onRedrawRequest  (std::function<void()> cb)        {}
    virtual void onDisplayAvailable(std::function<void(bool)> cb)   {}

    // Link protocol and features of the display(s) behind this transport.
    // onVersion fires when a display answers the library's version query.
    // protocolLevel(): major<<8|minor, 1.0 when unknown.  caps(): GFX_CAP_* bits the
    // display declared; GFX_CAPS_UNKNOWN (everything allowed) until one answers, so a
    // sketch on a single plain transport sees no change.
    virtual void     onVersion(std::function<void(uint8_t, uint8_t, uint32_t)> cb) {}
    virtual uint16_t protocolLevel() const { return GFX_PROTOCOL_1_0; }
    virtual uint32_t caps()          const { return GFX_CAPS_UNKNOWN; }

    // Pixel readback answers (BC_CMD_PIXEL_CHECKSUM / BC_CMD_PIXEL_DATA, see Protocol.h), used by
    // ESP32PhoneDisplay::readChecksum() / readPixels().  source tells displays apart when there
    // are several (MultiTransport passes its entry number, others 0).  Runs in the receive task;
    // the payload is only valid during the call.  Default: no back channel, no readback.
    using PixelReplyFn = std::function<void(uint8_t source, uint8_t cmd, const uint8_t *payload, size_t len)>;
    virtual void onPixelReply(PixelReplyFn cb) {}

    // The displays connected now; returns how many were put in list.  The default is one, of type
    // Other, while canSend() is true: enough for a custom transport.
    virtual uint8_t displays(GfxDisplayInfo *list, uint8_t max) {
        if (!canSend()) { _soloId = 0; return 0; }
        if (!max) return 0;
        if (!_soloId || _soloEpoch != linkEpoch()) { _soloId = gfxNewDisplayId(); _soloEpoch = linkEpoch(); _soloSince = millis(); }
        GfxDisplayInfo d;
        d.id = _soloId;
        strncpy(d.name, gfxDisplayTypeName(d.type), sizeof(d.name) - 1);
        d.connectedMs = millis() - _soloSince;
        d.caps = caps();
        d.protocol = protocolLevel();
        d.canCapture = (d.caps & GFX_CAP_READBACK) != 0;
        list[0] = d;
        return 1;
    }
    // Send the readback requests that follow to this display only (an id from displays();
    // 0 = the transport chooses).  Only matters where one transport has several displays.
    virtual void setReader(uint32_t id) { (void)id; }

    // Font cache answers (BC_CMD_FONT_HAVE, see Protocol.h), used by ESP32PhoneDisplay::setFont().
    // source tells displays apart when there are several (MultiTransport passes its entry number,
    // DualTransport 0 = BLE and 1 = WiFi, others 0).  Runs in the receive task; the payload is
    // only valid during the call.  Default: no back channel.
    using FontReplyFn = std::function<void(uint8_t source, const uint8_t *payload, size_t len)>;
    virtual void onFontReply(FontReplyFn cb) {}

    // The displays that can answer a question right now, one bit per source (bit n = source n),
    // and what each one declared in its version answer (GFX_CAPS_UNKNOWN until it answers).
    // setFont() asks these displays which fonts they already keep, and waits for each of them.
    // Default 0: no back channel, so fonts are always sent (as before).
    virtual uint32_t replySources() const                 { return 0; }
    virtual uint32_t sourceCaps(uint8_t source) const     { (void)source; return caps(); }

    // Changes every time a display connects or joins.  ESP32PhoneDisplay sends a font again
    // after a change, because the new display has not got it.  0 (default) = not tracked: the
    // library then only notices a reconnect when canSend() goes false and true again.
    virtual uint32_t linkEpoch()     const { return 0; }

    // ── Flow control hooks used by MultiTransport (optional) ──────────────────
    // Bytes send() can take right now without waiting.  SIZE_MAX (default)
    // means "unknown": the transport blocks inside send() with its own
    // timeouts, exactly as before.  Must not block.
    virtual size_t txSpace() const { return (size_t)-1; }

    // Close the current client from the sketch side (the link then goes
    // through the normal disconnect path, and the client may reconnect).
    // Used to cut a display that has stopped draining.  No-op by default.
    virtual void disconnectClient() {}

    // ── A real display next to the remote ones (optional) ─────────────────────
    // A transport that has a real Adafruit_GFX display attached (MultiTransport::add(tft))
    // returns it here.  ESP32PhoneDisplay then makes every drawing call on it too, as plain
    // Adafruit_GFX calls: nothing is encoded, decoded or buffered for it.
    virtual Adafruit_GFX *localDisplay() { return nullptr; }

    // Called by RemoteTouchScreen from the sketch task whenever the sketch looks at touch, so a
    // real touch panel can be polled without any extra call in the sketch.  No-op by default.
    virtual void pollInput() {}

private:
    uint32_t _soloId = 0, _soloEpoch = 0, _soloSince = 0;   // for the default displays()
};

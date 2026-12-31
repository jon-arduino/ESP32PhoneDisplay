#include "WiFiTransport.h"
#include <string.h>

// ─────────────────────────────────────────────────────────────────────────────
//  Design notes
//
//  GfxClients keeps the byte stream whole: it takes pieces from the shared buffer, puts pings
//  between frames, and paints a new phone before anything else.  Here:
//
//  1. ONE WRITER at a time: write() is called only by GfxClients, under its own lock.
//
//  2. NEVER USE AsyncClient::write() TO RETRY.  write() = add() + send() and returns 0 if the
//     send() step fails even though add() already queued the bytes.  A retry then queues them
//     twice, in the middle of a frame.  Use add() to queue (0 only when nothing was queued)
//     and send() separately to push.
//
//  3. NEVER CONTINUE AFTER A PARTIAL PIECE.  write() answers false, and the phone is dropped;
//     it reconnects, resets its parser and is painted again.
//
//  The task sleeps for TASK_SLEEP_MS between iterations so IDLE and other tasks get CPU
//  time — no watchdog starvation.
// ─────────────────────────────────────────────────────────────────────────────

static constexpr uint32_t TASK_SLEEP_MS  = 10;   // task yield interval
static constexpr uint32_t WRITE_TIMEOUT  = 5000; // max ms the phone takes nothing before it is dropped (must stay < the 9 s pong timeout)

// ─────────────────────────────────────────────────────────────────────────────
//  Constructor
// ─────────────────────────────────────────────────────────────────────────────
WiFiTransport::WiFiTransport(const char *ssid, const char *password,
                             const char *mdnsHostname, uint16_t tcpPort)
    : _ssid(ssid), _password(password),
      _mdnsHostname(mdnsHostname), _tcpPort(tcpPort),
      _deviceName(mdnsHostname)
{
    _clients.setStallMs(WRITE_TIMEOUT);
    _clients.onPingSent([this]() { _ping.onPingSent(); });
    _clients.onPong([this]() { _ping.onPongReceived(); });
}

// ─────────────────────────────────────────────────────────────────────────────
//  begin()
// ─────────────────────────────────────────────────────────────────────────────
void WiFiTransport::begin()
{
    // Heap allocations here — safe, called from setup() after scheduler starts
    if (!_bufferSize) _bufferSize = psramFound() ? MAX_TX : SMALL_TX;
    if (!_clients.begin(_bufferSize)) Serial.println("[WiFi] not enough memory for the transmit buffer");

    WiFi.mode(_apSsid ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(_ssid, _password);
    Serial.print("[WiFi] Connecting");

    uint32_t start   = millis();
    uint32_t timeout = _apSsid ? _staTimeoutMs : portMAX_DELAY;

    while (WiFi.status() != WL_CONNECTED) {
        if (_apSsid && (millis() - start >= timeout)) {
            Serial.println("\n[WiFi] STA timeout — starting SoftAP");
            WiFi.disconnect(true);
            startSoftAP();
            return;
        }
        delay(500);
        Serial.print(".");
    }

    Serial.printf("\n[WiFi] Connected — IP: %s\n",
                  WiFi.localIP().toString().c_str());
    _apMode = false;
    applyPowerSave();   // idle: modem sleep; connected: awake
    startMDNS();
    startTCPServer();
    spawnTask();
}

// ─────────────────────────────────────────────────────────────────────────────
//  GraphicsTransport interface
// ─────────────────────────────────────────────────────────────────────────────

bool WiFiTransport::canSend() const
{
    AsyncClient *c = _client;
    return c != nullptr && c->connected();
}

size_t WiFiTransport::txSpace() const { return canSend() ? _clients.txSpace() : 0; }

bool WiFiTransport::isConnected() const
{
    return _apMode || (WiFi.status() == WL_CONNECTED);
}

// One whole frame per call.  Waits only while the buffer is full.
void WiFiTransport::send(const uint8_t *data, uint16_t len)
{
    if (data && len) _clients.send(data, len);
}

// Returns when what was drawn has been handed to TCP (not: drawn by the phone).
void WiFiTransport::flush() { _clients.flushWait(); }
void WiFiTransport::reset() { _clients.clear(); }

// ─────────────────────────────────────────────────────────────────────────────
//  GfxClientLink: moving bytes (see the notes at the top)
// ─────────────────────────────────────────────────────────────────────────────
bool WiFiTransport::ready(uint32_t id)
{
    std::lock_guard<std::recursive_mutex> g(_io);
    AsyncClient *c = _client;
    return c && id == _clientId && c->connected() && c->space() >= GfxClients::CHUNK;
}

bool WiFiTransport::write(uint32_t id, const uint8_t *data, size_t len)
{
    std::lock_guard<std::recursive_mutex> g(_io);
    size_t   sent  = 0;
    uint32_t start = millis();
    while (sent < len) {
        AsyncClient *c = _client;                    // the disconnect handler clears it first
        if (!c || id != _clientId || !c->connected()) return false;
        const size_t queued = c->add(reinterpret_cast<const char *>(data + sent), len - sent);
        if (queued) {
            sent += queued;
            start = millis();
            c->send();                               // push; if it fails the data stays queued
        } else {
            if (millis() - start > WRITE_TIMEOUT) return false;
            delay(1);
        }
    }
    return true;
}

void WiFiTransport::close(uint32_t id)
{
    std::lock_guard<std::recursive_mutex> g(_io);
    AsyncClient *c = _client;
    if (c && id == _clientId) c->close();
}

// ─────────────────────────────────────────────────────────────────────────────
//  Background task — send what is waiting, ping, drop a silent phone
//
//  Sleeps TASK_SLEEP_MS between iterations so IDLE and other tasks run.
// ─────────────────────────────────────────────────────────────────────────────
void WiFiTransport::taskFunc(void *arg)
{
    static_cast<WiFiTransport *>(arg)->runTask();
}

void WiFiTransport::runTask()
{
    for (;;) {
        // Sleep first — gives IDLE and loopTask guaranteed CPU time each cycle
        vTaskDelay(pdMS_TO_TICKS(TASK_SLEEP_MS));

        if (!canSend()) {
            _ping.onDisconnected();
            continue;
        }

        _ping.tick(millis());                        // logs a late answer
        _clients.drain();
        _clients.service();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  switchToSoftAP()
// ─────────────────────────────────────────────────────────────────────────────
void WiFiTransport::switchToSoftAP()
{
    if (!_apSsid) {
        Serial.println("[WiFi] switchToSoftAP: call setSoftAP() first");
        return;
    }
    if (_apMode) return;

    Serial.println("[WiFi] Switching to SoftAP...");

    if (AsyncClient *c = _client) {
        gone(c);
        c->close();
    }
    if (_server) { _server->end(); delete _server; _server = nullptr; }
    MDNS.end();

    WiFi.disconnect(true);
    startSoftAP();
}

// ─────────────────────────────────────────────────────────────────────────────
//  Private helpers
// ─────────────────────────────────────────────────────────────────────────────
void WiFiTransport::startSoftAP()
{
    _apMode = true;
    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP(_apSsid, _apPassword)) {
        Serial.println("[WiFi] ERROR: softAP() failed");
        return;
    }
    IPAddress ip(192, 168, 4, 1);
    WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0));
    Serial.printf("[WiFi] SoftAP — SSID: %s  IP: %s\n",
                  _apSsid, WiFi.softAPIP().toString().c_str());
    WiFi.setSleep(_powerSave || gfxBluetoothActive());   // modem sleep must stay on while BLE is on
    startMDNS();
    startTCPServer();
    spawnTask();
}

void WiFiTransport::startMDNS()
{
    if (!MDNS.begin(_deviceName.c_str())) {
        Serial.println("[WiFi] ERROR: mDNS failed");
        return;
    }
    MDNS.addService("uart", "tcp", _tcpPort);
    MDNS.addServiceTxt("uart", "tcp", "board", "ESP32");
    MDNS.addServiceTxt("uart", "tcp", "version", "1.0");
    Serial.printf("[WiFi] mDNS: %s.local port %d\n", _deviceName.c_str(), _tcpPort);
}

void WiFiTransport::startTCPServer()
{
    _server = new AsyncServer(_tcpPort);
    _server->onClient([](void *arg, AsyncClient *client) {
        static_cast<WiFiTransport *>(arg)->onClientConnected(client);
    }, this);
    _server->begin();
    Serial.printf("[WiFi] TCP server on port %d\n", _tcpPort);
}

void WiFiTransport::spawnTask()
{
    if (_taskHandle != nullptr) return;
    // Core 0 — away from loopTask (core 1), alongside WiFi stack.
    // Task sleeps TASK_SLEEP_MS each cycle so IDLE0 runs freely.
    xTaskCreatePinnedToCore(
        taskFunc, "wifi_transport", 6144, this, 1, &_taskHandle, 0);
}

void WiFiTransport::onClientConnected(AsyncClient *client)
{
    // dropLink() test aid: during the hold-off, accept and immediately close.
    // Same pattern as closing the previous client below: the onDisconnect handler
    // deletes the AsyncClient.
    if (_holdOff) {
        if ((int32_t)(millis() - _holdOffUntilMs) < 0) {
            Serial.println("[WiFi] TEST: hold-off active, closing new connection");
            client->onDisconnect([](void *, AsyncClient *c) { delete c; }, nullptr);
            client->close();
            return;
        }
        _holdOff = false;      // hold-off over
    }

    AsyncClient *prev = _client;
    const uint32_t prevId = _clientId;
    if (prev) {
        _client = nullptr;
        Serial.printf("[WiFi] new connection from %s replaces the one from %s (newest wins)\n",
                      client->remoteIP().toString().c_str(), prev->remoteIP().toString().c_str());
        prev->close();
    }

    client->setNoDelay(true);

    client->onData([](void *arg, AsyncClient *c, void *data, size_t len) {
        auto *self = static_cast<WiFiTransport *>(arg);
        if (self->_client == c) self->_clients.receive(self->_clientId, static_cast<uint8_t *>(data), len);
    }, this);

    client->onDisconnect([](void *arg, AsyncClient *c) {
        auto *self = static_cast<WiFiTransport *>(arg);
        Serial.println("[WiFi] iPhone disconnected");
        self->gone(c);
        { std::lock_guard<std::recursive_mutex> g(self->_io); }   // wait out a write that holds it
        delete c;
    }, this);

    client->onError([](void *arg, AsyncClient *c, int8_t error) {
        Serial.printf("[WiFi] Client error: %d\n", error);
        static_cast<WiFiTransport *>(arg)->gone(c);
    }, this);

    client->onTimeout([](void*, AsyncClient *c, uint32_t time) {
        Serial.printf("[WiFi] TCP timeout at %u ms\n", time);
        c->close();
    }, this);

    _clientId = gfxNewDisplayId();
    _client = client;
    applyPowerSave();   // phone connected: radio awake for low latency
    _ping.onConnected();

    Serial.printf("[WiFi] iPhone connected from %s\n",
                  client->remoteIP().toString().c_str());

    const String ip = client->remoteIP().toString();
    const bool added = prev ? _clients.replace(prevId, _clientId, ip.c_str())
                            : _clients.add(_clientId, ip.c_str());
    if (!added) client->close();                    // no place in the shared buffer
}

// The current connection ended; nothing to do for one that was replaced.
void WiFiTransport::gone(AsyncClient *c)
{
    if (_client != c) return;
    _client = nullptr;
    applyPowerSave();   // no phone: back to modem sleep
    _ping.onDisconnected();
    { std::lock_guard<std::recursive_mutex> g(_io); }
    _clients.remove(_clientId);
}

// TEST AID — see WiFiTransport.h.
void WiFiTransport::dropLink(uint32_t holdOffMs)
{
    Serial.printf("[WiFi] TEST: dropping link (refusing connections for %u ms)\n",
                  (unsigned)holdOffMs);

    if (holdOffMs > 0) {
        _holdOffUntilMs = millis() + holdOffMs;
        _holdOff        = true;
    } else {
        _holdOff = false;
    }

    _clients.closeAll("test dropLink");
}

// A socket the test can watch and hold back.
#pragma once
#include <WiFi.h>
#include <atomic>
#include <vector>

struct Phone {                        // the far end; outlives the AsyncClient the transport deletes
    std::vector<uint8_t> got;
    bool closed = false, deleted = false;
    std::atomic<size_t> room{5744};  // what space() says
    size_t most = 5744;               // what one add() takes
    int refuse = 0;                   // add() calls that take nothing
};

class AsyncClient {
public:
    AsyncClient(Phone &p, uint8_t ip) : phone(p), _ip(ip) {}
    ~AsyncClient() { phone.deleted = true; }
    bool connected() const { return !phone.closed; }
    size_t space() const { return phone.room; }
    size_t add(const char *d, size_t n)
    {
        if (phone.refuse) { phone.refuse--; return 0; }
        n = std::min(n, std::min(phone.most, phone.room.load()));
        phone.got.insert(phone.got.end(), d, d + n);
        return n;
    }
    bool send() { return true; }
    void setNoDelay(bool) {}
    IPAddress remoteIP() const { return IPAddress(10, 0, 0, _ip); }
    // As AsyncTCP does, the disconnect handler runs inside close(); it deletes this.
    void close()
    {
        if (phone.closed) return;
        phone.closed = true;
        if (_gone) _gone(_goneArg, this);
    }
    void onData(void (*f)(void *, AsyncClient *, void *, size_t), void *a)      { data = f; dataArg = a; }
    void onDisconnect(void (*f)(void *, AsyncClient *), void *a)                { _gone = f; _goneArg = a; }
    void onError(void (*)(void *, AsyncClient *, int8_t), void *) {}
    void onTimeout(void (*)(void *, AsyncClient *, uint32_t), void *) {}
    void (*data)(void *, AsyncClient *, void *, size_t) = nullptr;
    void *dataArg = nullptr;
    Phone &phone;

private:
    uint8_t _ip;
    void (*_gone)(void *, AsyncClient *) = nullptr;
    void *_goneArg = nullptr;
};

class AsyncServer;
inline AsyncServer *hostServer = nullptr;
class AsyncServer {
public:
    AsyncServer(uint16_t) { hostServer = this; }
    void onClient(void (*f)(void *, AsyncClient *), void *a) { _f = f; _a = a; }
    void begin() {}
    void end() {}
    AsyncClient *connect(Phone &p, uint8_t ip) { AsyncClient *c = new AsyncClient(p, ip); _f(_a, c); return c; }

private:
    void (*_f)(void *, AsyncClient *) = nullptr;
    void *_a = nullptr;
};

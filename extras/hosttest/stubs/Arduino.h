// Host stub of the few Arduino pieces the library uses, for the tests in extras/hosttest.
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <functional>
#include <algorithm>
#include <chrono>
#include <thread>
#include <string>

#ifndef ARDUINO
#define ARDUINO 100
#endif
#define PROGMEM
#define pgm_read_byte(a)    (*(const uint8_t *)(a))
#define pgm_read_word(a)    (*(const uint16_t *)(a))
#define pgm_read_dword(a)   (*(const uint32_t *)(a))
typedef bool boolean;
using std::min;
using std::max;
class __FlashStringHelper;
class String
{
public:
    String(const char *s = "") : _s(s ? s : "") {}
    const char *c_str() const { return _s.c_str(); }
    unsigned length() const { return (unsigned)_s.size(); }
private:
    std::string _s;
};

inline uint32_t hostSkipMs = 0;          // tests add to this to let time pass at once
inline uint32_t millis()
{
    static const auto t0 = std::chrono::steady_clock::now();
    return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count() + hostSkipMs;
}
inline void delay(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline void yield() {}
inline bool psramFound() { return false; }
inline double radians(double d) { return d * M_PI / 180.0; }
inline double degrees(double r) { return r * 180.0 / M_PI; }

class Print
{
public:
    virtual ~Print() = default;
    virtual size_t write(uint8_t c) = 0;
    virtual int availableForWrite() { return 0; }
    virtual size_t write(const uint8_t *b, size_t n) { size_t k = 0; while (n--) k += write(*b++); return k; }
    size_t write(const char *s) { return s ? write((const uint8_t *)s, strlen(s)) : 0; }
    size_t print(const char *s) { return write(s); }
    size_t print(char c) { return write((uint8_t)c); }
    size_t print(int v) { char b[16]; snprintf(b, sizeof b, "%d", v); return write(b); }
    size_t print(unsigned v) { char b[16]; snprintf(b, sizeof b, "%u", v); return write(b); }
    size_t println(const char *s = "") { size_t n = write(s); return n + write((const uint8_t *)"\r\n", 2); }
    size_t printf(const char *fmt, ...) __attribute__((format(printf, 2, 3)))
    {
        char b[512];
        va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
        return write((const uint8_t *)b, n < 0 ? 0 : std::min((size_t)n, sizeof b - 1));
    }
};

class HostSerial : public Print
{
public:
    bool quiet = false;
    size_t write(uint8_t c) override { if (!quiet) fputc(c, stdout); return 1; }
    void begin(unsigned long) {}
    int  available() { return 0; }
    int  read() { return -1; }
};
extern HostSerial Serial;

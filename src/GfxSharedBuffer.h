// GfxSharedBuffer.h -- one outgoing byte ring that several displays read, each at its own pace.
//
// A frame is written once.  Every reader has its own position, and the space behind the slowest
// reader is free to reuse.  With no readers, what is written is not kept.
//
// Not thread safe: the transport that owns it holds its own lock around every call.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

class GfxSharedBuffer {
public:
    static constexpr int MAX_READERS = 4;

    GfxSharedBuffer() = default;
    GfxSharedBuffer(const GfxSharedBuffer &) = delete;
    GfxSharedBuffer &operator=(const GfxSharedBuffer &) = delete;
    ~GfxSharedBuffer() { free(_data); }

    // Allocate the ring.  Call once, before anything else; false if there is no memory.
    bool begin(size_t capacity) {
        if (_data) return capacity == _capacity;
        _data = static_cast<uint8_t *>(malloc(capacity));
        _capacity = _data ? capacity : 0;
        return _data != nullptr;
    }
    size_t capacity() const { return _capacity; }

    // A new reader starts at the newest end.  Returns its id, or -1 when all are taken.
    int addReader() {
        for (int i = 0; i < MAX_READERS; i++) {
            if (!_used[i]) { _used[i] = true; _pos[i] = _head; return i; }
        }
        return -1;
    }
    void removeReader(int id) { if (valid(id)) _used[id] = false; }

    // Bytes written and not yet read by this reader.
    size_t pending(int id) const { return valid(id) ? (size_t)(_head - _pos[id]) : 0; }

    // Bytes that can be written now without overwriting what the slowest reader still needs.
    size_t freeSpace() const {
        size_t most = 0;
        for (int i = 0; i < MAX_READERS; i++) if (pending(i) > most) most = pending(i);
        return _capacity - most;
    }

    // All of data, or nothing: a frame is never split by a full buffer.
    bool append(const uint8_t *data, size_t len) {
        if (len > freeSpace()) return false;
        if (len == 0) return true;
        size_t at = (size_t)(_head % _capacity);
        size_t first = len < _capacity - at ? len : _capacity - at;
        memcpy(_data + at, data, first);
        memcpy(_data, data + first, len - first);
        _head += len;
        return true;
    }

    // Copy up to max pending bytes to out and move this reader past them.
    size_t read(int id, uint8_t *out, size_t max) {
        size_t n = pending(id) < max ? pending(id) : max;
        if (n == 0) return 0;
        size_t at = (size_t)(_pos[id] % _capacity);
        size_t first = n < _capacity - at ? n : _capacity - at;
        memcpy(out, _data + at, first);
        memcpy(out + first, _data, n - first);
        _pos[id] += n;
        return n;
    }

    // Throw away everything not yet read; the readers stay.
    void clear() { for (int i = 0; i < MAX_READERS; i++) _pos[i] = _head; }

private:
    bool valid(int id) const { return id >= 0 && id < MAX_READERS && _used[id]; }

    uint8_t *_data = nullptr;
    size_t   _capacity = 0;
    uint64_t _head = 0;                     // bytes ever written
    uint64_t _pos[MAX_READERS] = {};        // bytes each reader has passed
    bool     _used[MAX_READERS] = {};
};

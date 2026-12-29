#pragma once
// -----------------------------------------------------------------------------
//  GfxMemory - ask before a large allocation
//
//  The library must run on any ESP32, with or without PSRAM.  A std::vector that cannot get its
//  memory restarts the board, so the optional big allocations (painting a new display, keeping
//  a copy of a font) ask here first and do without when the answer is no.
// -----------------------------------------------------------------------------
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#ifndef GFX_HEAP_RESERVE
#define GFX_HEAP_RESERVE 16384     // left over for WiFi, Bluetooth and the sketch
#endif

// Tests set this to pretend that memory is short.
inline size_t &gfxMemoryLimit()
{
    static size_t limit = SIZE_MAX;
    return limit;
}

// True when `copies` blocks of `bytes` can be had now, with the reserve to spare.
inline bool gfxRoomFor(size_t bytes, int copies = 1)
{
    if (bytes > gfxMemoryLimit()) return false;
    void *volatile a = malloc(bytes);
    void *volatile b = copies > 1 ? malloc(bytes) : nullptr;
    void *volatile spare = malloc(GFX_HEAP_RESERVE);
    const bool ok = a && spare && (copies < 2 || b);
    free(spare);
    free(b);
    free(a);
    return ok;
}

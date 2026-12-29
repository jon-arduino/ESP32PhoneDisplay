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

// True when a block of `bytes` can be had now, with `reserve` bytes to spare.
inline bool gfxRoomFor(size_t bytes, size_t reserve = GFX_HEAP_RESERVE)
{
    if (bytes > gfxMemoryLimit()) return false;
    void *volatile a = malloc(bytes);
    void *volatile spare = malloc(reserve);
    const bool ok = a && spare;
    free(spare);
    free(a);
    return ok;
}

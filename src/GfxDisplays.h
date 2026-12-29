// GfxDisplays.h -- what a sketch can ask about the displays that are connected.
// See ESP32PhoneDisplay::displays() and setReadSource().
#pragma once

#include <Arduino.h>
#include <atomic>
#include "GraphicsProtocol.h"
#include "Protocol.h"

enum class GfxDisplayType : uint8_t { Other, Ble, WiFi, Web, Tft };

struct GfxDisplayInfo {
    uint32_t       id          = 0;      // new for every connection, never reused since boot
    GfxDisplayType type        = GfxDisplayType::Other;
    char           name[24]    = {0};    // IP address for WiFi and web ("IP (2)" if shared), else the type
    uint32_t       connectedMs = 0;      // how long it has been connected
    bool           visible     = true;   // showing the picture now
    bool           hasInput    = true;   // owns touch and keys now
    bool           canCapture  = true;   // can answer readback
    uint16_t       protocol    = GFX_PROTOCOL_1_0;
    uint32_t       caps        = GFX_CAPS_UNKNOWN;
    uint8_t        number      = 1;      // used to build name: which one at its address
};

static constexpr uint8_t GFX_MAX_DISPLAYS = 12;

inline uint32_t gfxNewDisplayId() {
    static std::atomic<uint32_t> last{0};
    return ++last;
}

// Is this a whole readback request?  Those go to one display, not to all of them.
inline bool gfxIsReadRequest(const uint8_t *d, size_t len) {
    return len >= 4 && len <= 16 && d[0] == 0xA5 && len == 3u + (d[1] | (d[2] << 8)) &&
           (d[3] == GFX_CMD_READ_CHECKSUM || d[3] == GFX_CMD_READ_PIXELS);
}

inline const char *gfxDisplayTypeName(GfxDisplayType t) {
    switch (t) {
        case GfxDisplayType::Ble:  return "Bluetooth";
        case GfxDisplayType::WiFi: return "WiFi";
        case GfxDisplayType::Web:  return "web";
        case GfxDisplayType::Tft:  return "TFT";
        default:                   return "display";
    }
}

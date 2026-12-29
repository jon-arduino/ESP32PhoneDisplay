// GfxSoloDisplay.h -- the bookkeeping for a transport that serves one display at a time
// (Bluetooth, the WiFi app): its id, how long it has been there, and what it has told us.
#pragma once

#include <functional>
#include <string.h>
#include "BackChannelParser.h"
#include "GfxDisplays.h"

class GfxSoloDisplay {
public:
    // The sketch's (or MultiTransport's) callbacks: the parser's own are taken by attach().
    std::function<void(bool)>                       onAvailable;
    std::function<void(uint8_t, uint8_t, uint32_t)> onVersion;

    void attach(BackChannelParser &p) {
        p.onDisplayAvailable([this](bool on) { _info.visible = on; if (onAvailable) onAvailable(on); });
        p.onVersion([this](uint8_t major, uint8_t minor, uint32_t caps) {
            _info.protocol = (uint16_t)((major << 8) | minor);
            _info.caps = caps;
            if (onVersion) onVersion(major, minor, caps);
        });
    }
    void connected(GfxDisplayType type, const char *name) {
        _info = GfxDisplayInfo();
        _info.id = gfxNewDisplayId();
        _info.type = type;
        _info.visible = false;              // until it says it is showing
        strncpy(_info.name, name, sizeof(_info.name) - 1);
        _since = millis();
    }
    // 0 or 1 entries.
    uint8_t list(GfxDisplayInfo *out, uint8_t max, bool live) const {
        if (!live || !max || !_info.id) return 0;
        out[0] = _info;
        out[0].connectedMs = millis() - _since;
        out[0].canCapture = (_info.caps & GFX_CAP_READBACK) != 0;
        return 1;
    }

private:
    GfxDisplayInfo _info;
    uint32_t       _since = 0;
};

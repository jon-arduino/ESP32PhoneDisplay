#pragma once
// -----------------------------------------------------------------------------
//  GfxInputOwner - which of several displays has touch and keys
//
//  Used by MultiTransport (one "who" per transport) and GfxClients (one per viewer).
//    * the first to send input owns it
//    * another takes over once the owner has been silent for the idle time with no finger down
//    * a finger held still sends nothing, so one that is down counts as lost only after 10 s
//      (or twice the idle time, if that is longer); the sketch then gets a touch-up first
//    * idle time 0 = no rule, everyone's input passes
//  Plain state, no locking and no clock: the caller passes millis() and locks if it needs to.
// -----------------------------------------------------------------------------
#include <stdint.h>
#include "Protocol.h"

class GfxInputOwner {
public:
    // What to do with one event.  liftX/liftY: where to put the touch-up when lift is set.
    struct Result {
        bool    accept = false;
        bool    lift = false;          // end the previous stroke before delivering this event
        bool    tookOver = false;
        int16_t liftX = 0, liftY = 0;
    };
    static constexpr uint32_t DEFAULT_IDLE_MS = 2000;
    static constexpr uint32_t LOST_FINGER_MS  = 10000;

    void     setIdleMs(uint32_t ms) { _idleMs = ms; }
    uint32_t idleMs() const         { return _idleMs; }

    // A key, or anything that is not a touch.
    Result key(int who, uint32_t now) { return decide(who, now); }

    Result touch(int who, uint8_t cmd, int16_t x, int16_t y, uint32_t now)
    {
        Result r = decide(who, now);
        if (!r.accept) return r;
        if (cmd == BC_CMD_TOUCH_UP) _fingerDown = false;
        else { _fingerDown = true; _x = x; _y = y; }
        return r;
    }

    // `who` is gone.  lift is set if it left a finger down.
    Result release(int who)
    {
        Result r;
        if (_owner != who) return r;
        r.accept = true;
        if (_fingerDown) lift(r);
        _owner = -1;
        return r;
    }

    int  holder() const      { return _owner; }          // last accepted, even if idle since
    bool fingerDown() const  { return _fingerDown; }
    // The owner now: -1 when nobody, or idle long enough for anyone to take over.
    int  owner(uint32_t now) const
    {
        if (_owner < 0) return -1;
        if (_idleMs && !_fingerDown && now - _lastMs >= _idleMs) return -1;
        return _owner;
    }

private:
    Result decide(int who, uint32_t now)
    {
        Result r;
        if (_idleMs && _owner >= 0 && _owner != who) {
            const uint32_t lost = 2 * _idleMs > LOST_FINGER_MS ? 2 * _idleMs : LOST_FINGER_MS;
            if (now - _lastMs < (_fingerDown ? lost : _idleMs)) return r;
        }
        if (_owner != who) {
            if (_fingerDown && _idleMs) lift(r);
            r.tookOver = true;
            _owner = who;
        }
        _lastMs = now;
        r.accept = true;
        return r;
    }
    void lift(Result &r)
    {
        r.lift = true;
        r.liftX = _x;
        r.liftY = _y;
        _fingerDown = false;
    }

    volatile int      _owner = -1;
    volatile bool     _fingerDown = false;
    volatile uint32_t _lastMs = 0;
    volatile int16_t  _x = 0, _y = 0;
    uint32_t          _idleMs = DEFAULT_IDLE_MS;
};

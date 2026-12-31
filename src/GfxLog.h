// GfxLog.h -- the outgoing commands, written once and read by any number of displays.
//
// It holds the ring (each display has its own place in it), the history that paints a display
// which joins late, the lock for both, and the rule for a full buffer.  One GfxClients uses one
// of its own; several can share one, and then each command is written once for all of them.
#pragma once

#include <Arduino.h>
#include <functional>
#include <mutex>
#include "GfxHistory.h"
#include "GfxMemory.h"
#include "GfxSharedBuffer.h"
#include "GraphicsProtocol.h"

class GfxLog {
public:
    static constexpr uint32_t WAIT_MS = 10000;   // block the sketch rather than drop a frame (which corrupts the picture)
    static constexpr int      MAX_USERS = 4;

    // Whoever holds places in the ring.
    class User {
    public:
        virtual ~User() = default;
        virtual void giveUpBehind(size_t len) = 0;   // lock held: stop reading for displays that leave no room for len
        virtual void closeGivenUp() = 0;             // lock free: close those
        virtual void cleared() = 0;                  // lock held: what was waiting has been thrown away
        virtual bool showing() const = 0;            // one of its displays is in front
        // For flushWait(), lock free: note what is waiting now, then send and say how it stands.
        enum Flush { NOBODY, BEHIND, DONE };         // DONE: one of its displays has all of it
        virtual void  markFlush() = 0;
        virtual Flush pushFlush() = 0;
    };

    std::mutex      mutex;      // hold it to touch ring or history
    GfxSharedBuffer ring;
    GfxHistory      history;    // settings that go with the start of the history
    // Set by whoever shares the log between several users: a display joined that the history
    // could not paint, so the sketch has to draw again.  Set before any display connects.
    std::function<void()> repaint;
    volatile uint32_t bytesIn = 0, stalls = 0, maxFill = 0;   // diagnostics, counted while a display reads

    // Takes a smaller buffer when there is no memory for the size asked for, down to one
    // full-size frame.  capacity() tells what it got.  Later calls keep the first buffer.
    bool begin(size_t capacity)
    {
        if (ring.capacity()) return true;
        if (capacity < GFX_MAX_FRAME_BYTES) capacity = GFX_MAX_FRAME_BYTES;
        for (;;) {
            const bool ok = gfxRoomFor(capacity) && ring.begin(capacity);
            if (ok || capacity == GFX_MAX_FRAME_BYTES) return ok;
            capacity = capacity / 2 > GFX_MAX_FRAME_BYTES ? capacity / 2 : GFX_MAX_FRAME_BYTES;
        }
    }
    size_t capacity() const { return ring.capacity(); }

    void attach(User &u) { std::lock_guard<std::mutex> g(mutex); for (User *&s : _users) if (!s) { s = &u; return; } }
    void detach(User &u) { std::lock_guard<std::mutex> g(mutex); for (User *&s : _users) if (s == &u) s = nullptr; }

    // Is a display of any other user in front?
    bool shownElsewhere(const User &me) const
    {
        for (const User *u : _users) if (u && u != &me && u->showing()) return true;
        return false;
    }

    // One whole frame, no bigger than capacity().  While there is no room, wait for the slowest
    // display; after WAIT_MS close whoever leaves none.  Dropping just this frame would corrupt
    // the picture; a display reconnects and is painted again.
    void write(const uint8_t *data, uint16_t len)
    {
        const uint32_t t0 = millis();
        for (;; stalls = stalls + 1) {
            const bool giveUp = millis() - t0 > WAIT_MS;
            {
                std::lock_guard<std::mutex> g(mutex);
                if (ring.append(data, len)) {
                    record(data, len);
                    if (ring.readers()) {
                        bytesIn = bytesIn + len;
                        const size_t fill = ring.capacity() - ring.freeSpace();
                        if (fill > maxFill) maxFill = fill;
                    }
                    return;
                }
                if (giveUp) for (User *u : _users) if (u) u->giveUpBehind(len);
            }
            if (giveUp) { for (User *u : _users) if (u) u->closeGivenUp(); }
            else delay(2);
        }
    }

    // Wait until at least one display, of any user, has been handed everything that was waiting
    // when this was called: a sketch that flushes each frame goes no faster than its fastest
    // display takes them.  A display that takes nothing is dropped by its user, which ends the wait.
    void flushWait()
    {
        for (User *u : _users) if (u) u->markFlush();
        for (;;) {
            bool behind = false;
            for (User *u : _users) {
                if (!u) continue;
                const User::Flush f = u->pushFlush();
                if (f == User::DONE) { for (User *o : _users) if (o && o != u) o->pushFlush(); return; }
                if (f == User::BEHIND) behind = true;
            }
            if (!behind) return;
            delay(1);
        }
    }

    // Throw away what is waiting to be sent.
    void clear()
    {
        std::lock_guard<std::mutex> g(mutex);
        ring.clear();
        for (User *u : _users) if (u) u->cleared();
    }

private:
    // A frame that has just gone into the ring: note where the picture starts and what the
    // settings were there.
    void record(const uint8_t *data, uint16_t len)
    {
        const uint8_t cmd = GfxHistory::command(data, len);
        if (GfxHistory::startsPicture(cmd)) { history.save(); ring.mark(len); }
        history.observe(data, len);
        if (cmd == GFX_CMD_CLOSE_DISPLAY) { history.save(); ring.mark(); }   // the screen is black again
        if (!history.intact()) ring.dropMark();
    }

    User *_users[MAX_USERS] = {};
};

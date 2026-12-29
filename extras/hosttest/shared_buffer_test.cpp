// GfxSharedBuffer: several readers of one ring, wrap-around, a slow reader, joins and leaves.
#include <GfxSharedBuffer.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)

int main()
{
    {
        GfxSharedBuffer b;
        CHECK(b.begin(10));
        const uint8_t six[6] = {1, 2, 3, 4, 5, 6};
        uint8_t out[16];

        CHECK(b.append(six, 6));            // no readers: not kept
        CHECK(b.freeSpace() == 10);

        int a = b.addReader();
        CHECK(b.pending(a) == 0);           // starts at the newest end
        CHECK(b.append(six, 6));
        int c = b.addReader();
        CHECK(b.pending(a) == 6 && b.pending(c) == 0);
        CHECK(!b.append(six, 6));           // a has not read: no room, nothing written
        CHECK(b.pending(a) == 6 && b.pending(c) == 0);
        CHECK(b.read(a, out, 16) == 6 && out[0] == 1 && out[5] == 6);
        CHECK(b.append(six, 6));            // wraps
        CHECK(b.read(c, out, 16) == 6 && out[0] == 1 && out[5] == 6);
        CHECK(b.freeSpace() == 4);          // a is now the slow one
        b.removeReader(a);
        CHECK(b.freeSpace() == 10);
        CHECK(b.pending(a) == 0 && b.read(a, out, 16) == 0);
        CHECK(b.append(six, 6));
        b.clear();
        CHECK(b.pending(c) == 0 && b.freeSpace() == 10);
        CHECK(!b.append(out, 11));          // larger than the ring
        for (int i = 0; i < GfxSharedBuffer::MAX_READERS - 1; i++) CHECK(b.addReader() >= 0);
        CHECK(b.addReader() == -1);
    }

    // The mark: replay from the last clear screen, while it still fits.
    {
        GfxSharedBuffer m;
        m.begin(10);
        const uint8_t d[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        uint8_t out[10];
        CHECK(!m.hasHistory());
        m.append(d, 4);
        m.append(d + 4, 3);
        m.mark(3);
        CHECK(m.hasHistory() && m.historySize() == 3);
        m.append(d, 6);                       // wraps; 9 bytes since the mark still fit
        CHECK(m.historySize() == 9);
        m.copyHistory(out);
        CHECK(out[0] == 5 && out[2] == 7 && out[3] == 1 && out[8] == 6);
        m.append(d, 2);
        CHECK(!m.hasHistory() && m.historySize() == 0);
        m.mark();
        CHECK(m.hasHistory() && m.historySize() == 0);
        m.clear();
        CHECK(!m.hasHistory());
    }

    // Random traffic: every reader must get exactly the bytes written since it joined.
    srand(1);
    GfxSharedBuffer b;
    b.begin(257);
    std::vector<uint8_t> written;
    struct R { int id; size_t at; };
    std::vector<R> readers;
    uint8_t frame[64], out[300];
    for (int step = 0; step < 200000; step++) {
        int what = rand() % 20;
        if (what == 0 && readers.size() < GfxSharedBuffer::MAX_READERS) {
            readers.push_back({b.addReader(), written.size()});
        } else if (what == 1 && !readers.empty()) {
            size_t i = rand() % readers.size();
            b.removeReader(readers[i].id);
            readers.erase(readers.begin() + i);
        } else if (what < 11) {
            size_t n = rand() % sizeof(frame);
            for (size_t i = 0; i < n; i++) frame[i] = (uint8_t)rand();
            size_t most = 0;
            for (auto &r : readers) if (written.size() - r.at > most) most = written.size() - r.at;
            bool fits = n <= 257 - most;
            CHECK(b.append(frame, n) == fits);
            if (fits) written.insert(written.end(), frame, frame + n);
        } else if (!readers.empty()) {
            R &r = readers[rand() % readers.size()];
            size_t n = b.read(r.id, out, rand() % sizeof(out));
            CHECK(memcmp(out, written.data() + r.at, n) == 0);
            r.at += n;
        }
        if (failures) break;
    }
    printf("%s shared buffer (%zu bytes through a 257 byte ring)\n", failures ? "FAIL" : "PASS", written.size());
    return failures ? 1 : 0;
}

// Exercise the real E5 callback, gesture routing and output mapping without
// starting a client. The session, decoder, FIFO and send target are local fakes.
// Build command: docs/CARPLAY-CIRCLE-VOLUME.md.
#ifdef NDEBUG
#error This test needs assertions enabled.
#endif
#include <assert.h>
#include <utime.h>
#define NBT_PAD_RAM "./"
#define NBT_PAD_PKG "./"
#define main unused_knob_main
#include "nbt_knob.cpp"
#undef main
#undef printf

namespace {
const char cp[] = "state=running\nphone=1\nsession=7\nreboot=0\nkind=carplay\n";
const char aa[] = "state=running\nphone=1\nsession=8\nreboot=0\nkind=android\n";
const char gear[] = "{\"gear\":3}\n";
void put(const char* path, const char* text = "") {
    FILE* f = fopen(path, "w");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}
int checks = 0;
void check(const char* name, bool ok) {
    if (!ok) { fprintf(stderr, "FAIL %s\n", name); exit(1); }
    ++checks;
}

struct FakeClient {
    bool online, fail, hideAtSend;
    std::vector<nbt::most::Msg> sent;
    FakeClient() : online(true), fail(false), hideAtSend(false) {}
    unsigned deviceId() { return 0x2025; }
    nbt::most::LinkState state() {
        if (hideAtSend) put("nbt-aa-hidden");
        return online ? nbt::most::kUp : nbt::most::kDetached;
    }
    bool send(const nbt::most::Msg& m) { sent.push_back(m); return !fail; }
};

struct Fixture {
    FakeClient client;
    nbt::PadInput input;
    FILE* fifo;
    long long t;
    int seq;
    uint16_t source;
    Fixture() : fifo(tmpfile()), t(nowMs()), seq(0), source(0x3002) {
        assert(fifo);
        g_fd = fileno(fifo);
        g_padOn = true;
        g_padCount = 0;
        put("touchpad"); put(PAD_OPTION);
        put("nbt-aa-state", cp); put("nbt-aa-gear", gear);
        pad_picture(1, t);
    }
    ~Fixture() {
        g_fd = -1; fclose(fifo);
        unlink("touchpad"); unlink(PAD_OPTION); unlink("nbt-aa-state"); unlink("nbt-aa-gear");
        unlink("nbt-aa-hidden"); unlink("nbt-aa-pdc"); unlink("decoder.debuginteraction");
        pad_picture(0, 0);
    }
    bool silent() { return client.sent.empty() && lseek(g_fd, 0, SEEK_END) == 0; }
    bool one(int delta) {
        if (client.sent.size() != 1 || lseek(g_fd, 0, SEEK_END)) return false;
        const nbt::most::Msg& m = client.sent.front();
        return m.src == client.deviceId() && m.dst == volume::kMaster && m.fblock == 0x20 && !m.inst &&
               m.fkt == volume::kVolActual && m.data.size() == 1 && m.data[0] == 1 &&
               m.opType == (delta == 1 ? 3 : 4);
    }
    bool nav(const char* lines) {
        char b[256] = {};
        assert(lseek(g_fd, 0, SEEK_SET) == 0);
        const ssize_t n = read(g_fd, b, sizeof(b));
        return client.sent.empty() && n == (ssize_t)strlen(lines) && !memcmp(b, lines, n);
    }
    void drain() {
        padProcess(client, input, g_padFrames, g_padCount, t);
        g_padCount = 0;
    }
    static void point(uint8_t* p, int x, int y, bool first) {
        p[0] = x >> 8; p[1] = x; p[2] = y >> 8; p[3] = y;
        p[4] = x < 0; p[5] = first || x < 0;
    }
    void frame(int x, int y, int x2, int y2, bool first, int copies = 1, int bytes = 13) {
        uint8_t d[13];
        d[0] = ++seq;
        point(d + 1, x, y, first); point(d + 7, x2, y2, false);
        nbt::most::View v = {};
        v.src = source; v.inst = 1; v.fkt = 0xC44; v.op = 0xC; v.data = d; v.len = bytes;
        for (int i = 0; i < copies; ++i) onE5(v, 0);
        for (unsigned i = 0; i < g_padCount && i < kPadFrames; ++i) g_padFrames[i].ms = t;
        drain();
        t += 80;
    }
    void lift() { frame(-1, 0, -1, 0, false); }
    void arc(int first, int end, float turns = 1, int copies = 1, int radius = 900) {
        const float a = 2 * 3.14159265f * turns / 27;
        for (int i = first; i < end; i += 2)
            frame(2048 + int(radius * cosf(i * a)), 2048 - int(radius * sinf(i * a)),
                  2048 + int(radius * cosf((i + 1) * a)), 2048 - int(radius * sinf((i + 1) * a)),
                  i == 0, copies);
    }
    void circle() { arc(0, 28); lift(); }
};

void interrupt(int reason) {
    Fixture f;
    f.arc(0, 14);
    switch (reason) {
    case 0: put("nbt-aa-state", aa); break;
    case 1: put("nbt-aa-hidden"); break;
    case 2: put("nbt-aa-gear", "{\"gear\":2}"); break;
    case 3: put("nbt-aa-state", "state=stopped\n"); break;
    case 4: put("nbt-aa-state", "state=running\nphone=1\nsession=9\nreboot=0\nkind=carplay\n"); break;
    case 5: unlink(PAD_OPTION); break;
    case 6: unlink("touchpad"); break;
    case 7: pad_picture(0, 0); break;
    case 8: put("decoder.debuginteraction"); break;
    case 9: put("nbt-aa-pdc", "{\"PDCStatus\":1}"); break;
    case 10: unlink("nbt-aa-gear"); break;
    case 11: put("nbt-aa-gear", "{\"error\":400}"); break;
    case 12: f.t += 320; break;
    case 13: { const utimbuf old = {1, 1}; assert(!utime("nbt-aa-state", &old)); break; }
    case 14: pad_picture(1, f.t - 3100); break;
    case 15: f.frame(2000, 2048, 2048, 2048, false, 1, 12); break;
    case 16: f.frame(6000, 2048, 2048, 2048, false); break;
    case 17: f.frame(2000, 2048, 2048, 2048, false, kPadFrames + 1); break;
    case 18: put("nbt-aa-gear", "{\"gear\":15}"); break;  // unavailable on some manual transmissions
    }
    f.drain();   // even when no more status frames came during the transition
    check("mid-touch cancellation", !f.input.tracking());
    put("nbt-aa-state", cp); put("nbt-aa-gear", gear); put(PAD_OPTION); put("touchpad");
    unlink("nbt-aa-hidden"); unlink("decoder.debuginteraction"); unlink("nbt-aa-pdc");
    pad_picture(1, nowMs());
    f.arc(14, 28); f.lift();
    check("no volume or navigation from cancelled tail", f.silent());
    f.circle();
    check("fresh stroke after cancellation", f.one(1));
}
} // namespace

int main() {
    char scratch[] = "/tmp/nbt-circle-XXXXXX";
    assert(mkdtemp(scratch) && !chdir(scratch));
    { Fixture f; f.arc(0, 28, 1, 2); check("hold until lift", f.silent()); f.lift(); f.lift();
      check("CW +1 once even with duplicate frames", f.one(1)); }
    { Fixture f; f.arc(0, 28, -1); f.lift(); check("CCW -1", f.one(-1)); }
    { Fixture f; f.circle(); f.arc(0, 28, -1); f.lift();
      check("separate strokes", f.client.sent.size() == 2 && f.client.sent[0].opType == 3 &&
            f.client.sent[1].opType == 4 && !lseek(g_fd, 0, SEEK_END)); }
    { Fixture f; f.source = 0x2021; f.circle(); check("not a physical controller", f.silent()); }
    { Fixture f; f.arc(0, 28, 1.25f); f.lift(); check("overshoot once", f.one(1)); }
    { Fixture f; f.arc(0, 28, 2); f.lift(); check("two turns not one deliberate loop", f.silent()); }
    { Fixture f; f.arc(0, 28, .70f); f.lift(); check("partial arc", f.silent()); }
    { Fixture f; f.arc(0, 28, 1, 1, 100); f.lift(); check("tiny loop", f.silent()); }
    { Fixture f; f.arc(0, 28); f.frame(2048, 2048, -1, 0, true); check("missing lift", f.silent()); }
    { Fixture f; f.arc(0, 12); f.frame(3950, 20, 200, 4000, false); f.arc(14, 28); f.lift();
      check("jump/scribble", f.silent()); }
    { Fixture f; f.frame(2000, 3600, 2000, 400, true); check("wait for lift", f.silent()); f.lift();
      check("fast swipe", f.nav("R 65536 7\n")); }
    { Fixture f; f.frame(2000, 400, 2000, 1300, true); f.frame(2000, 2200, 2000, 3600, false); f.lift();
      check("up swipe", f.nav("R 65536 -7\n")); }
    { Fixture f; f.frame(400, 2200, 3400, 2050, true); f.lift(); check("right tilt", f.nav("K 22 1\nK 22 0\n")); }
    { Fixture f; f.frame(3400, 2000, 400, 2100, true); f.lift(); check("left tilt", f.nav("K 21 1\nK 21 0\n")); }
    { Fixture f; f.frame(2000, 2100, -1, 0, true); check("single tap", f.silent()); f.t += 120;
      f.frame(2048, 2080, -1, 0, true); check("double tap", f.nav("K 23 1\nK 23 0\n")); }
    { Fixture f; unlink(PAD_OPTION); f.frame(2000, 3600, 2000, 400, true);
      check("opt-out still streams live", f.nav("R 65536 7\n")); f.circle(); check("off", f.client.sent.empty()); }
    { Fixture f; put("nbt-aa-state", aa); f.frame(2000, 3600, 2000, 400, true);
      check("Android Auto streams live", f.nav("R 65536 7\n")); f.circle(); check("Android Auto", f.client.sent.empty()); }
    { Fixture f; put("nbt-aa-gear", "{\"gear\":2}"); f.circle(); check("reverse", f.silent()); }
    { Fixture f; put("nbt-aa-gear", "{\"gear\":15}"); f.circle(); check("unknown gear drops loop", f.silent());
      f.frame(2000, 3600, 2000, 400, true); f.lift(); check("unknown gear keeps navigation", f.nav("R 65536 7\n")); }
    { Fixture f; pad_picture(0, 0); f.circle(); check("window not visible", f.silent()); }
    { Fixture f; f.client.online = false; f.circle(); check("no link", f.silent()); }
    { Fixture f; f.client.fail = true; f.circle(); f.drain(); check("no retry on send failure", f.one(1)); }
    { Fixture f; f.client.hideAtSend = true; f.circle(); check("recheck at dispatch", f.silent()); }
    for (int i = 0; i < 19; ++i) interrupt(i);
    volume::Out o = {};
    check("only single steps", !volume::step(0, o) && !volume::step(2, o) && !volume::step(-2, o));
    assert(!chdir("/") && !rmdir(scratch));
    printf("PASS: %d checks\n", checks);
}

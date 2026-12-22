// One completed C44 stroke -> one signed step, ordinary navigation, or neither.
// Adapted from the portable carplay-circle-volume recognizer. No I/O.
#ifndef NBT_CIRCLE_VOLUME_HPP
#define NBT_CIRCLE_VOLUME_HPP

#include <math.h>
#include <string.h>
#include "touchpad.hpp"

namespace nbt {

class CircleVolume {
    struct Point { float x, y; };
    enum { kMax = 104 };   // four seconds at 25 Hz, with room for the lift
    Point points_[kMax];
    int n_;
    float path_;
    long long start_, last_;
    bool jump_;

    static float distance(Point a, Point b) {
        const float x = b.x - a.x, y = b.y - a.y;
        return sqrtf(x * x + y * y);
    }

public:
    enum { kLostMs = 300, kMaxMs = 4000 };
    CircleVolume() : n_(0), path_(0), start_(0), last_(0), jump_(false) {}
    bool open() const { return n_ != 0; }
    void reset() { n_ = 0; path_ = 0; jump_ = false; }
    bool expired(long long ms) const { return open() && (ms - last_ > kLostMs || ms - start_ > kMaxMs); }

    bool add(int x, int y, long long ms) {
        if (x > 4095 || y > 4095 || n_ == kMax) return false;
        // Pad Y increases toward the dashboard. In screen coordinates positive angles turn clockwise.
        const Point p = { x / 4095.f, (4095 - y) / 4095.f };
        if (!n_) start_ = ms;
        last_ = ms;
        if (n_) {
            const float d = distance(points_[n_ - 1], p);
            if (d < .004f) return true;  // stationary jitter
            if (d > .28f) jump_ = true;
            path_ += d;
        }
        points_[n_++] = p;
        return true;
    }

    // Replay only straight strokes and taps. In particular a failed loop must not scroll.
    // A fast straight flick can traverse the entire pad in two samples.
    bool navigation() const {
        return path_ < .10f || distance(points_[0], points_[n_ - 1]) >= .72f * path_;
    }

    int step() const {
        if (n_ < 12 || last_ - start_ < 280 || path_ < .50f || jump_ || navigation()) return 0;
        Point center = {0, 0}, low = points_[0], high = low;
        for (int i = 0; i < n_; ++i) {
            const Point p = points_[i];
            center.x += p.x; center.y += p.y;
            if (p.x < low.x) low.x = p.x;
            if (p.x > high.x) high.x = p.x;
            if (p.y < low.y) low.y = p.y;
            if (p.y > high.y) high.y = p.y;
        }
        if (distance(low, high) < .14f) return 0;
        center.x /= n_; center.y /= n_;
        float sum = 0, sum2 = 0, angle = 0, travel = 0;
        for (int i = 0; i < n_; ++i) {
            const float r = distance(center, points_[i]);
            sum += r; sum2 += r * r;
            if (!i) continue;
            const float ax = points_[i - 1].x - center.x, ay = points_[i - 1].y - center.y;
            const float bx = points_[i].x - center.x, by = points_[i].y - center.y;
            const float a = atan2f(ax * by - ay * bx, ax * bx + ay * by);
            angle += a; travel += fabsf(a);
        }
        const float radius = sum / n_, turns = fabsf(angle) / (2 * 3.14159265f);
        if (radius < .055f || radius > .42f || sum2 / n_ - radius * radius > .34f * .34f * radius * radius ||
            turns < .82f || turns > 1.45f || fabsf(angle) < .78f * travel) return 0;
        if (turns < .95f && distance(points_[0], points_[n_ - 1]) > .72f * radius) return 0;
        return angle > 0 ? 1 : -1;
    }
};

class PadInput {
public:
    enum Mode { kOff, kNormal, kNavOnly, kCircle }; // kNavOnly: hold/filter loops, no volume
    struct Out { Touchpad::Out nav; int step; };

    PadInput() : mode_(kOff), session_(0), waitFirst_(false), previousMs_(-1000) { clear(); }
    bool tracking() const { return circle_.open(); }
    void cancel() {
        clear();
        waitFirst_ = true;   // a tail after a lost packet or a context change is not a new touch
    }
    void context(Mode mode, unsigned session, long long ms) {
        if (mode != mode_ || session != session_) {
            if (tracking() || mode_ == kCircle) cancel();
            else clear();
            mode_ = mode; session_ = session;
        }
        if (circle_.expired(ms)) cancel();
    }
    Out feed(const uint8_t* d, size_t n, long long ms) {
        Out out = {};
        if (mode_ == kOff) return out;
        if (!d || n < 13) { cancel(); return out; }
        if (mode_ == kNormal && !waitFirst_) {
            out.nav = pad_.feed(d, n, ms);
            return out;
        }
        // DSI may deliver a copy per receiver. Do not walk backwards over the same pair.
        if (ms - previousMs_ < 60 && !memcmp(d, previous_, 13)) return out;
        memcpy(previous_, d, 13);
        previousMs_ = ms;
        sample(d + 1, ms - 40, out);
        sample(d + 7, ms, out);
        return out;
    }

private:
    void clear() {
        circle_.reset();
        pad_ = Touchpad();
        pending_.turn = pending_.key = 0;
    }
    void sample(const uint8_t* s, long long ms, Out& out) {
        if (s[4] > 1) {
            // The documented "no position" filler can occur inside a valid touch.
            if (memcmp(s, "\x0f\xff\x0f\xff\x0f\x03", 6)) cancel();
            return;
        }
        if (s[5] > 1) { cancel(); return; }
        const bool fresh = !s[4] && s[5];
        if (waitFirst_ && !fresh) return;
        waitFirst_ = false;
        if (mode_ == kNormal) { pad_.sample(s, ms, out.nav); return; }
        if (fresh && tracking()) clear();   // missing lift: never commit a step on the next touch
        if (!tracking() && !fresh) return;
        if (!s[4]) {
            if (!circle_.add(s[0] << 8 | s[1], s[2] << 8 | s[3], ms)) { cancel(); return; }
            pad_.sample(s, ms, pending_);
            return;
        }
        pad_.sample(s, ms, pending_);
        if (mode_ == kCircle) out.step = circle_.step();
        if (out.step || !circle_.navigation()) clear();
        else {
            out.nav = pending_;
            pending_.turn = pending_.key = 0;
            circle_.reset();   // keep Touchpad's tap history
        }
    }
    Mode mode_;
    unsigned session_;
    bool waitFirst_;
    long long previousMs_;
    uint8_t previous_[13];
    Touchpad pad_;
    Touchpad::Out pending_;
    CircleVolume circle_;
};

}   // namespace nbt
#endif

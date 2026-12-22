// volume.hpp - the car's volume and mute from the web page. The single step is also used by nbt_knob.
// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Valentin Radu
//
// Car traces & HmiMain3D disassembly (2026-12-16):
//   - AudioMaster (100F, FBlock 20/00) owns the car's actual volume: fkt 200 (CVolumeActual) accepts Increment (op 3, {01})
//     and Decrement (op 4, {01}) from any MOST client and answers with fkt C08 (CVisibleVolumeIndicator: 01, level u16 BE,
//     kind 00 entertainment / 19 telephone, max).
//   - HmiMain3D (2021/2023) only shows its on-screen volume bar popup when CDevVolumeControl also sees a knob step on
//     15/0C fkt C01 op Status ({02 01} up / {01 01} down, then {00 00} released). Sending both changes the real volume AND
//     brings up iDrive's native volume bar.
//   - Real comfort mute (HmiMain3D CHmiAudioSink::getCurrentMuteStatus / unMute): ConnectionMaster (100E, FBlock 03/00)
//     connection 0x0008. BuildHighSyncConnection (fkt 053, op 6, {handle hi, lo, 00, 08}) mutes; RemoveHighSyncConnection
//     (fkt 054, op 6, {handle hi, lo, 00, 08}) unmutes. 100E updates 03/00 fkt C03 (HighSyncConnectionTable), which makes
//     HmiMain3D's CHmiVolumeIndicatorService::onHighSyncConnectionTableExt show the native mute icon; 15/0C fkt C04 ({01},
//     then {00}) to iDrive triggers its popup right away.
#ifndef NBT_REMOTE_VOLUME_HPP
#define NBT_REMOTE_VOLUME_HPP
#include <stdint.h>
#include <deque>
#include <vector>

namespace volume {

enum {
    kKnob = 0xC01, kMute = 0xC04, kPanel = 0x3002,
    kMaster = 0x100F, kVolActual = 0x200,
    kConnMaster = 0x100E, kBuildConn = 0x053, kRemoveConn = 0x054, kMuteConn = 0x0008
};
enum { kAnswerMs = 800, kGapMs = 60, kQueue = 6 };
const int kKnobReleaseMs = 40, kMuteReleaseMs = 150;
struct Out { uint16_t src, dst; uint8_t fb, inst; uint16_t fkt; uint8_t op; uint8_t d[4]; int n; };

// One relative step only. No simulated panel press, mute change, retries or queue.
inline bool step(int delta, Out& o) {
    if (delta != 1 && delta != -1) return false;
    o.src = 0; o.dst = kMaster; o.fb = 0x20; o.inst = 0x00; o.fkt = kVolActual;
    o.op = (uint8_t)(delta > 0 ? 0x03 : 0x04);
    o.d[0] = 0x01; o.n = 1;
    return true;
}

template<class Message> inline void message(const Out& o, uint16_t device, Message& m) {
    m.txType = 0; m.varTag = 1; m.varVal = 0;
    m.src = (o.fb == 0x20 || o.fb == 0x03) ? device : o.src;
    m.dst = o.dst;
    m.fblock = o.fb; m.inst = o.inst; m.fkt = o.fkt; m.opType = o.op; m.hdrTag = 0xFFFFu;
    m.data.assign(o.d, o.d + o.n);
}

class Volume {
public:
    Volume() : src_(kPanel), idrive_(0x2021), handle_(0x0201), state_(kIdle), at_(0), key_(0), released_(false),
               answered_(false), level_(-1), max_(100), kind_(0), muted_(false), connSeen_(false), muteAt_(-100000),
               changed_(false), failed_(false) {}
    void idriveAt(uint16_t a) { if (a) idrive_ = a; }
    // the panel's own message (kept to learn src if not 3002 and timestamp real mute presses)
    void seen(uint16_t fkt, uint16_t src, uint16_t /*dst*/, uint8_t first, long long now) {
        if (fkt != kKnob && fkt != kMute) return;
        if (src) src_ = src;
        if (fkt == kMute && first == 1) muteAt_ = now;
    }
    // AudioMaster's 20/00 fkt C08
    void level(const uint8_t* d, size_t n, long long now) {
        if (n < 5) return;
        const int l = d[1] << 8 | d[2], m = d[4] ? d[4] : 100;
        if (!connSeen_) {
            if (l) muted_ = false;
            else if (now - muteAt_ < 1000) muted_ = true;
        }
        level_ = l; max_ = m; kind_ = d[3];
        changed_ = true;
        if (state_ != kIdle && key_ != 0) answered_ = true;
    }
    // ConnectionMaster's 03/00 fkt C03 ({00 00} then {id hi, id lo, state} per connection): 0x0008 = front comfort mute
    void connections(const uint8_t* d, size_t n) {
        if (n < 2) return;
        bool m = false;
        for (size_t i = 2; i + 2 < n; i += 3) {
            const uint16_t id = (uint16_t)((unsigned)d[i] << 8 | d[i + 1]);
            if (id == kMuteConn) { m = true; break; }
        }
        const bool was = muted_;
        connSeen_ = true;
        muted_ = m;
        if (m != was) {
            changed_ = true;
            if (state_ != kIdle) answered_ = true;
        }
    }
    // ConnectionMaster's 03/00 fkt 053/054 ResultAck (op D)
    void muteAck(uint16_t fkt, uint8_t op) {
        if ((fkt != kBuildConn && fkt != kRemoveConn) || op != 0xD) return;
        if (state_ != kIdle && key_ == 0) answered_ = true;
    }
    void press(int key) { if (want_.size() < kQueue) want_.push_back(key); }   // 1 up, -1 down, 0 mute
    void tick(long long now, std::vector<Out>* out) {
        if (state_ == kDown) {
            const int relMs = key_ ? kKnobReleaseMs : kMuteReleaseMs;
            if (!released_ && now - at_ >= relMs) { emitUi(false, out); released_ = true; }
            if (released_) {
                const bool sure = (key_ > 0 && level_ >= max_) || (key_ < 0 && level_ == 0);   // at the ends nothing answers
                if (answered_ || sure) { if (now - at_ >= relMs + kGapMs) state_ = kIdle; }
                else if (now - at_ >= kAnswerMs) { failed_ = true; want_.clear(); state_ = kIdle; }
            }
        }
        if (state_ == kIdle && !want_.empty()) {
            key_ = want_.front();
            want_.pop_front();
            answered_ = false;
            released_ = false;
            if (key_ == 0) {
                muteAt_ = now;
                const bool wantMute = !muted_;
                emitUi(true, out);
                emitMute(wantMute, out);
                if (!connSeen_) { muted_ = wantMute; changed_ = true; }   // optimistic until C03 arrives
            } else {
                if (muted_) emitMute(false, out);                         // turning the knob unmutes too
                emitUi(true, out);
                Out o = {};
                if (step(key_ > 0 ? 1 : -1, o)) out->push_back(o);
            }
            state_ = kDown;
            at_ = now;
        }
    }
    bool busy() const { return state_ != kIdle || !want_.empty(); }
    void letGo(std::vector<Out>* out) { want_.clear(); if (state_ == kDown && !released_) emitUi(false, out); state_ = kIdle; }
    bool changed() { const bool c = changed_; changed_ = false; return c; }
    bool failed() { const bool f = failed_; failed_ = false; return f; }   // nobody answered
    int level() const { return level_; }   // -1: not known yet
    int max() const { return max_; }
    int kind() const { return kind_; }
    bool muted() const { return muted_; }

private:
    enum State { kIdle, kDown };
    uint16_t src_, idrive_, handle_;
    std::deque<int> want_;
    State state_;
    long long at_;
    int key_;
    bool released_, answered_;
    int level_, max_, kind_;
    bool muted_, connSeen_;
    long long muteAt_;
    bool changed_, failed_;

    uint16_t nextHandle() {
        const uint16_t h = handle_;
        handle_ = (uint16_t)(handle_ >= 0x02FF ? 0x0201 : handle_ + 1);
        return h;
    }
    void emitMute(bool mute, std::vector<Out>* out) {
        const uint16_t h = nextHandle();
        Out o = {};
        o.src = 0; o.dst = kConnMaster; o.fb = 0x03; o.inst = 0x00;
        o.fkt = (uint16_t)(mute ? kBuildConn : kRemoveConn);
        o.op = 0x06;
        o.d[0] = (uint8_t)(h >> 8); o.d[1] = (uint8_t)(h & 0xFF);
        o.d[2] = (uint8_t)(kMuteConn >> 8); o.d[3] = (uint8_t)(kMuteConn & 0xFF);
        o.n = 4;
        out->push_back(o);
    }
    void emitUi(bool down, std::vector<Out>* out) {
        Out o = {};
        o.src = src_; o.dst = idrive_; o.fb = 0x15; o.inst = 0x0C;
        o.fkt = (uint16_t)(key_ ? kKnob : kMute);
        o.op = 0x0C;
        o.n = key_ ? 2 : 1;
        o.d[0] = (uint8_t)(!down ? 0 : key_ > 0 ? 2 : 1);
        o.d[1] = (uint8_t)(down && key_ ? 1 : 0);
        out->push_back(o);
    }
};

}   // namespace volume
#endif

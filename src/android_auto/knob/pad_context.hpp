// Main thread only. Never authorize a volume change from a cached session or
// just the absence of the hidden flag: ask for the decoder's visible window too.
#ifndef NBT_PAD_CONTEXT_HPP
#define NBT_PAD_CONTEXT_HPP

#include <errno.h>
#include <sys/stat.h>
#include <time.h>
#include "circle_volume.hpp"
#include "../pad_picture.h"
#include "../../idrive/vehicle_feed.hpp"

namespace nbt {

inline bool padRead(const char* path, char* text, size_t size, bool heartbeat = false) {
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    struct stat st;
    const time_t now = heartbeat ? time(0) : 0;
    const bool live = !heartbeat || (fstat(fd, &st) == 0 && now >= st.st_mtime && now - st.st_mtime <= 5);
    const ssize_t n = live ? read(fd, text, size - 1) : 0;
    close(fd);
    text[n > 0 ? n : 0] = 0;
    return n > 0;
}

inline PadInput::Mode padContext(long long ms, unsigned& session) {
    session = 0;
    if (access(NBT_PAD_RAM "nbt-aa-hidden", F_OK) == 0 || errno != ENOENT ||
        access(NBT_PAD_PKG "touchpad", F_OK) != 0) return PadInput::kOff;
    if (access(PAD_OPTION, F_OK) != 0) return PadInput::kNormal;

    char state[160];
    if (!padRead(NBT_PAD_RAM "nbt-aa-state", state, sizeof(state), true) ||
        strncmp(state, "state=running\n", 14)) return PadInput::kOff;
    const char* id = strstr(state, "\nsession=");
    char end;
    if (!id || sscanf(id, "\nsession=%u%c", &session, &end) != 2 || end != '\n' || !session)
        return PadInput::kOff;
    if (strstr(state, "\nkind=android\n")) return PadInput::kNormal;
    if (!strstr(state, "\nkind=carplay\n") || access(NBT_PAD_PKG "decoder.debuginteraction", F_OK) == 0)
        return PadInput::kOff;

    // driving.gear is published by the HMI, independently of the GPS option.
    // Unknown/malformed, reverse (2), or a camera opening ahead of the gear: don't arm.
    char text[64];
    int gear = 0;
    const char position = padRead(NBT_PAD_RAM "nbt-aa-gear", text, sizeof(text)) &&
        sscanf(text, " { \"gear\" : %d %c", &gear, &end) == 2 && end == '}' ? vfeed::gearLetter(gear) : '?';
    if (position == 'R') return PadInput::kOff;
    if (padRead(NBT_PAD_RAM "nbt-aa-pdc", text, sizeof(text))) {
        int pdc;
        if (sscanf(text, " { \"PDCStatus\" : %d", &pdc) == 1 && pdc == 1) return PadInput::kOff;
    }
    long long shown = 0;
    const int fd = open(PAD_PICTURE, O_RDONLY);
    if (fd < 0) return PadInput::kOff;
    const bool ok = read(fd, &shown, sizeof(shown)) == sizeof(shown);
    close(fd);
    if (!ok || shown <= 0 || shown > ms || ms - shown > 3000) return PadInput::kOff;
    return position == '?' ? PadInput::kNavOnly : PadInput::kCircle;
}

}   // namespace nbt
#endif

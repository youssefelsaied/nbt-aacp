/* The page can have focus before the first frame, or while the decoder hides
 * a stale stream. Publish a short-lived positive indication at window refresh
 * (2 s), not on the video frame path. Both processes use CLOCK_MONOTONIC. */
#ifndef NBT_PAD_PICTURE_H
#define NBT_PAD_PICTURE_H

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

#ifndef NBT_PAD_RAM
#define NBT_PAD_RAM "/fs/ram3/"
#define NBT_PAD_PKG "/var/opt/hmi/data/rw/NbtAndroidAutoRT/"
#endif
#define PAD_PICTURE NBT_PAD_RAM "nbt-aa-pad-picture"
#define PAD_OPTION NBT_PAD_PKG "carplay.circle-volume"

static inline void pad_picture(int shown, long long now)
{
    if (!shown || access(PAD_OPTION, F_OK) != 0) {
        unlink(PAD_PICTURE);
        return;
    }
    const int fd = open(PAD_PICTURE ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    const int ok = write(fd, &now, sizeof(now)) == sizeof(now);
    close(fd);
    if (ok)
        rename(PAD_PICTURE ".tmp", PAD_PICTURE);
}

#endif

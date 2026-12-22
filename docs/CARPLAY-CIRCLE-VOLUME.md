# Touchpad circle volume for CarPlay

Target: original NBT in a 2015 F10 with the iDrive Touch controller. This
requires the `next` C44 input path, matching decoder and iDrive plugin. It
is not a coding option for stock iDrive or an add-on for an older binary.
No NBT Evo, non-touch controller or in-car compatibility is claimed.

In **Settings → Interaction**, enable **Use controller touchpad in CarPlay /
Android Auto**, then **Touchpad circles adjust volume in CarPlay** (off by
default). Return to the picture. The second option is local to iDrive; it
sets `carplay.circle-volume`, separate from `touchpad`. Untick it to restore
live swipe handling. Reset values also clears it.

Draw one smooth, medium circle with one finger, then lift. Clockwise requests
one volume step up, counterclockwise one down. Lift between circles. No hold,
mute, repeat, simulated knob key or retry. This is the NBT's current volume,
not a separate iPhone gain. Only a running, visible CarPlay session can act.
The controller's physical knob is independent. With circles active, vertical
swipes, long side swipes and double taps use the usual navigation rules at
lift. Loops do not scroll. Android Auto retains live pad navigation.

The gesture requires physical controller input from `3002`, a recent session
heartbeat and decoder window indication, and a known non-reverse gear. A
hidden or stale picture, reverse, parking display, session change, missing
lift or lost input cancels a stroke. Unknown gear (including `15` on some
manual cars) blocks volume steps but keeps ordinary swipes and double taps.
C44 does not identify palms or count fingers. Malformed
positions, large jumps and irregular paths cannot produce a step, but the
geometry thresholds and direction still require hardware validation.

## Offline verification

From the repository root on Linux, with GCC and zlib development headers:

```sh
(
  cd src/android_auto/knob &&
  g++ -std=gnu++0x -Wall -O1 -Iref test_circle_volume_host.cpp \
    ref/dsi_client.cpp ref/most/client.cpp ref/car/ccs_input.cpp \
    -pthread -ldl -lm -o /tmp/circle-test && /tmp/circle-test
)
g++ -Wall -Wextra src/android_auto/knob/test_touchpad_host.cpp \
  -o /tmp/touchpad-host && /tmp/touchpad-host
g++ -std=gnu++98 -Wall -Wextra -Isrc/remote -Isrc/android_auto/knob/ref \
  src/remote/test_remote_host.cpp -lz -o /tmp/remote-host && /tmp/remote-host
```

The integration test feeds synthetic two-sample frames through the production
callback, reads the resulting navigation lines and captures volume requests
in memory. The simulated send failure is intentional. No connection to a car
is made. These checks do not replace the licensed QNX package build or confirm
that a particular controller reports the expected coordinates.

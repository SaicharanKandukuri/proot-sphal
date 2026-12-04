# Using KDE from Termux

This is an experimental Mali/PRoot setup, not a replacement for stock
Termux:X11. Complete the [KDE setup](KDE_X11.md) first, including its matching
Termux:X11 Android app and Termux companion package. The Android app must be
open to see the desktop. A working X11 terminal does not by itself prove that
KWin is using the GPU.

In Termux, start the X server, then enter the Ubuntu guest:

```sh
termux-x11 :0 -ac -noreset &
proot-distro login --shared-tmp ubuntu
```

In the guest, launch KDE:

```sh
/opt/proot-sphal/bin/launch-kde.sh
```

Use `SHIM_AHB_SOCKET=1 /opt/proot-sphal/bin/launch-kde.sh` only with the
experimental glamor fork build. Do not enable the Android direct-present debug
property for normal use. The standard launch still copies the final frame to
the Android viewer; the direct-present path is a test probe, not a supported
zero-copy mode.

## Current direct-present probe

To reproduce the current experiment, use the `termux-x11-universal-debug`
APK and `termux-companion packages` artifact from the
[successful fork build](https://github.com/RandomCoderOrg/termux-x11/actions/runs/47279303175)
of `experiment/kwin-glamor` at `c97b577`. Install the APK on Android and the
artifact's `.deb` in Termux, as described in the [KDE setup](KDE_X11.md#1-termuxx11-fork).
Do not mix these with the stock or previously pinned KDE build. Start a fresh
X server in Termux with glamor:

```sh
termux-x11 :0 -ac -noreset -glamor &
proot-distro login --shared-tmp ubuntu
```

In the guest, run the KDE launcher with AHardwareBuffer import and X11 flips:

```sh
SHIM_AHB_SOCKET=1 SHIM_PRESENT_COPY=0 /opt/proot-sphal/bin/launch-kde.sh
```

The fork's Android direct layer is disabled by default. For a controlled test,
enable it from an Android shell (for example, `adb shell` on a connected
computer) after the viewer has connected to the current X server:

```sh
setprop debug.termux_x11.direct_present_probe 1
```

Set the property to `0` to return to the GLES viewer, and restart the X server
and Android viewer if a callback timeout leaves presentation stalled. The
probe requires Android API 31 or later and an eligible full-display
AHardwareBuffer. It may show incorrect colors or orientation, and foreground
recovery is not yet reliable. It still makes a producer-side full-frame copy;
do not use it as a daily desktop configuration. See the
[feasibility checkpoint](ZERO_COPY_FEASIBILITY.md) for measurements and gaps.

From another guest shell, check the active compositor:

```sh
qdbus6 org.kde.KWin /KWin supportInformation
```

Look for OpenGL compositing and the Mali renderer. If the desktop stays black
or applications paint incorrectly, first confirm that the Android viewer is
connected to the current X server and that the APK and companion package came
from the same build. The [graphics checkpoint](ZERO_COPY_FEASIBILITY.md)
records known color, resize, and recovery limits. Close the KDE session with
Ctrl-C in its launch shell, then exit Termux:X11 from its Android notification.

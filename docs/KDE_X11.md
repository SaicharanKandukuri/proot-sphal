# KDE Plasma X11 on the Mali bridge

This is the experimental route to the decorated, accelerated Plasma/KWin X11
session described in the [graphics checkpoint](KWIN_GRAPHICS_CONTRACT.md).
The tested guest was AArch64 Ubuntu 26.04 with KWin X11 6.6.4. The device must
expose a readable `/vendor/lib64/egl/libGLES_mali.so`; this is not a recipe for
other GPU vendors or HAL layouts. Keep the Termux:X11 Android viewer open.
The `-ac` X11 flag in the base launch command disables X access control for
this local test session; do not expose its socket to untrusted clients.

## 1. Termux:X11 fork

Start with the [Termux and Ubuntu instructions](../README.md#termux). Replace
the stock Android Termux:X11 app **and** its Termux companion package with a
matching build of the [AHardwareBuffer-export fork at `fbffcd3`](https://github.com/RandomCoderOrg/termux-x11/tree/fbffcd36d2437cfac08adcbf8aba04e73b4eaf44).
The private X11 request used by the GLX bridge is not in stock Termux:X11.

Download the `termux-x11-universal-debug` APK and `termux-companion packages`
from the [successful fork Actions run for `fbffcd3`](https://github.com/RandomCoderOrg/termux-x11/actions/runs/46623429682).
Install the standalone debug APK through Android and install the
matching `.deb` in Termux with `apt install --allow-downgrades ./termux-x11-*-all.deb` after
extracting the artifact there. A debug APK signed differently from an
existing installation may require uninstalling that Android app first;
preserve its data/settings if needed. Restart the X11
server after changing either half. Do not mix the fork APK with the stock
companion or a different workflow run.

If those artifacts expire, the fork maintainer can rerun its
[Build workflow](https://github.com/RandomCoderOrg/termux-x11/actions/workflows/debug_build.yml)
on `feat/kwin-ahb-current`; verify the commit is still `fbffcd3` before using
the result. The live desktop was tested with a local APK built from that
commit, not the Actions APK, which has only passed CI.

## 2. Guest graphics libraries

Check `cat /etc/os-release` before continuing; the following KWin build needs
Ubuntu 26.04. For a clean guest, run the [rerunnable setup](../README.md#ubuntu-rerunnable-setup)
with `--kde`, then use the launch command in section 3. The manual build steps
below remain available for inspecting or modifying the sources. If building
manually, complete the [Ubuntu build block](../README.md#ubuntu-manual-build-reference)
first, including its libhybris installation and `glxinfo -B` check. Stop the
blocking `glxgears` demo with Ctrl-C. That block builds the baseline ZenFox
revision; KWin additionally needs the following GLX texture-from-pixmap fork.
In the same Ubuntu guest, build it beside the baseline source (do not apply
the baseline ZenFox patch loop to this fork):

```bash
cd "$HOME"
git clone https://github.com/SaicharanKandukuri/Mali_Termux-WSI.git Mali_Termux-WSI-kwin
git -C Mali_Termux-WSI-kwin checkout --detach ed335b6ce33a2db973687a76953e59742f6a9c4e
for patch in "$HOME"/proot-sphal/patches/mali-kwin/*.patch; do
  git -C Mali_Termux-WSI-kwin apply "$patch"
done
spv="$HOME/.local/spirv-cross"
common_flags="-O2 -g0 -Wall -fPIC -D_LARGEFILE64_SOURCE"
common_flags+=" -include $HOME/android-headers-30/android/log.h"
common_flags+=" -I$HOME/Vulkan-Headers/include"
common_flags+=" -I$HOME/android-headers-30 -I$spv/include"
cd "$HOME/Mali_Termux-WSI-kwin"
CFLAGS="$common_flags" CXXFLAGS="$common_flags" \
LDFLAGS="-L$spv/lib -Wl,-z,noexecstack" \
  make -j2 GLIBC=1 TARGET=aarch64-linux-gnu PREFIX=/usr \
    SCANNER=/usr/bin/wayland-scanner BUILD=build-guest gl egl
```

## 3. Patched KWin

Ubuntu 26.04 has the matching KWin X11 package. Install Plasma and the source
build dependencies, then build KWin without replacing the packaged system
files. The two local patches clear redundant GLX pixmap rebinds and, when
enabled, avoid a blocking XDamage region reply during drags.

```bash
apt-get install -y plasma-desktop plasma-session-x11 kwin-x11 dbus-x11 xterm cmake ninja-build git
. /etc/os-release
printf 'Types: deb-src\nURIs: http://ports.ubuntu.com/ubuntu-ports/\nSuites: %s %s-updates %s-backports %s-security\nComponents: main universe restricted multiverse\nSigned-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg\n' \
  "$VERSION_CODENAME" "$VERSION_CODENAME" "$VERSION_CODENAME" "$VERSION_CODENAME" \
  > /etc/apt/sources.list.d/kwin-build-debsrc.sources
apt-get update
apt-get build-dep -y kwin-x11

git clone --branch v6.6.4 --depth 1 https://github.com/KDE/kwin-x11.git "$HOME/kwin-x11-tfp"
for patch in "$HOME"/proot-sphal/patches/kwin-x11/*.patch; do
  git -C "$HOME/kwin-x11-tfp" apply --check "$patch"
  git -C "$HOME/kwin-x11-tfp" apply "$patch"
done
cmake -S "$HOME/kwin-x11-tfp" -B "$HOME/kwin-x11-tfp/build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DBUILD_TESTING=OFF -DKWIN_BUILD_KCMS=OFF
cmake --build "$HOME/kwin-x11-tfp/build" --target kwin_x11 --parallel 2
```

Start a new `:0` session from Termux, then enter the guest with
`proot-distro login --shared-tmp ubuntu`. Run this in that guest shell. The
launcher starts Plasma with the patched KWin directly, keeping KWin's GL
library path separate from other desktop applications:

```bash
/opt/proot-sphal/bin/launch-kde.sh
```

With the experimental Termux:X11 `-glamor` build, use
`SHIM_AHB_SOCKET=1 /opt/proot-sphal/bin/launch-kde.sh`. This selects the
AHardwareBuffer DRI3 transport; glamor rejects the shim's raw-FD fallback.
Leave the flag unset for the normal X11 build.

If the Mali loader reports a dependency under a `/vendor/lib64` subdirectory,
set `HYBRIS_EXTRA_LIB_DIRS` to that directory before running the launcher.

On Mali-G57, the splash and a brief black transition can take around a minute.
The desktop and panel appeared without opening another X client. If they stay
black, check KWin's compositor status and loaded libraries before retrying.

Keep `XDG_CONFIG_HOME` on persistent guest storage. With `--shared-tmp`,
`/tmp` resolves to Termux's temporary directory, not the guest's original
`/tmp`; switching between them hides a saved theme and panel layout. If KWin
needs a preserved GL build, prepend that library directory only for the
`kwin_x11` command. Starting `startplasma-x11` with it makes applications
inherit the same library and can break Qt Quick rendering.

From a terminal within Plasma, confirm the active compositor with
`qdbus6 org.kde.KWin /KWin supportInformation`: it should report OpenGL
compositing, not QPainter or llvmpipe. If the desktop is black, inspect the
loaded GL/EGL paths in
`/proc/$(pgrep -o kwin_x11)/maps` before treating a successful `glxinfo`
result as proof of a working KWin path. The flag `KWIN_X11_FULL_DAMAGE=1`
trades precise damage rectangles for full-buffer repaint; unset it if
small-damage overdraw dominates on your setup.

The earlier Pixel session loaded a preserved `libGL.so.1` whose exact source
snapshot has not been recovered; its hashes are in the
[checkpoint](KWIN_GRAPHICS_CONTRACT.md#working-session-checkpoint-2026-12-01).
The pinned fork GL and source-built KWin in this recipe produced a visible,
OpenGL-composited Plasma desktop on Mali-G57. The KWin binary was built off-device
from the pinned source and patches; the full on-device compile has not yet been
completed, and the Pixel result has not been reproduced with this exact build.

## 4. Plasma panel shadows

The floating panel can republish its X11 shadow hundreds of times while a
window crosses it. The [Plasma Workspace patch](../patches/plasma-workspace/0001-plasmashell-coalesce-panel-shadow-updates.patch)
combines same-frame margin changes and skips unchanged shadow state. Build
`plasmashell` from the matching v6.6.7 source in the Ubuntu guest. The tested
binary was built with Ubuntu 26.04 development packages; this exact in-guest
build has not yet been verified:

```bash
apt-get build-dep -y plasma-workspace
git clone --branch v6.6.7 --depth 1 https://github.com/KDE/plasma-workspace.git "$HOME/plasma-workspace-shadow"
patch="$HOME/proot-sphal/patches/plasma-workspace/0001-plasmashell-coalesce-panel-shadow-updates.patch"
git -C "$HOME/plasma-workspace-shadow" apply --check "$patch"
git -C "$HOME/plasma-workspace-shadow" apply "$patch"

# Ubuntu 26.04 has some Plasma development packages at 6.6.4. This is a
# build-only version check override; the source patch does not change it.
sed -i 's/set(PROJECT_DEP_VERSION "6.6.7")/set(PROJECT_DEP_VERSION "6.6.4")/' \
  "$HOME/plasma-workspace-shadow/CMakeLists.txt"
cmake -S "$HOME/plasma-workspace-shadow" -B "$HOME/plasma-workspace-shadow/build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$HOME/plasma-workspace-shadow/build" --target plasmashell --parallel 2
sed -i 's/set(PROJECT_DEP_VERSION "6.6.4")/set(PROJECT_DEP_VERSION "6.6.7")/' \
  "$HOME/plasma-workspace-shadow/CMakeLists.txt"
```

From a terminal in the same KDE guest and DBus session, keep the graphics
exports from section 3. Plasma's `--replace` option replaces
the packaged panel shell with the built one:

```bash
/opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so \
  env LD_LIBRARY_PATH="$HOME/kwin-x11-tfp/build/bin:$HOME/Mali_Termux-WSI-kwin/build-guest:/opt/proot-sphal/lib/zenfox:/opt/proot-sphal/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
  "$HOME/plasma-workspace-shadow/build/bin/plasmashell" --replace
```

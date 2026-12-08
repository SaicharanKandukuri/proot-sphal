#!/usr/bin/env bash
set -euo pipefail

driver=${1:-/vendor/lib64/egl/libGLES_mali.so}
[[ -r $driver ]] || { printf 'Mali driver is not readable: %s\n' "$driver" >&2; exit 2; }
[[ -S /tmp/.X11-unix/X0 ]] || { echo 'Start Termux:X11 :0 and enter the guest with --shared-tmp' >&2; exit 2; }
[[ -x $HOME/kwin-x11-tfp/build/bin/kwin_x11 && -d $HOME/Mali_Termux-WSI-kwin/build-guest ]] || {
    echo 'Run setup-guest.sh --kde before launching Plasma' >&2
    exit 2
}

export DISPLAY=:0 XDG_SESSION_TYPE=x11 XDG_CURRENT_DESKTOP=KDE
export XDG_CONFIG_HOME=${XDG_CONFIG_HOME:-$HOME/.config}
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp/kwin-kde-runtime}
mkdir -p "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
export GLX_LORIE_AHB=1 SHIM_PRESENT_COPY=${SHIM_PRESENT_COPY:-1} KWIN_X11_FULL_DAMAGE=1
kwriteconfig6 --file kwinrc --group Compositing --key GLStrictBinding true

kwin_libs="$HOME/kwin-x11-tfp/build/bin:$HOME/Mali_Termux-WSI-kwin/build-guest:/opt/proot-sphal/lib/zenfox:/opt/proot-sphal/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec /opt/proot-sphal/bin/proot-sphal-run "$driver" env KWIN_LIBS="$kwin_libs" KDEWM=/opt/proot-sphal/bin/launch-kwin.sh dbus-run-session -- startplasma-x11

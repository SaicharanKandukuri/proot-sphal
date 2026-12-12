#!/usr/bin/env bash
set -euo pipefail

usage() {
    printf 'Usage: %s [--kde]\nRun inside an AArch64 Ubuntu proot-distro guest with --shared-tmp.\n' "$0" >&2
}

if (($# > 1)) || { (($# == 1)) && [[ $1 != --kde ]]; }; then
    usage
    exit 2
fi
build_kde=${1:-}
jobs=$(nproc)
repo=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
lock=$repo/build/source-lock.json

[[ $(uname -m) == aarch64 ]] || { echo 'AArch64 guest required' >&2; exit 2; }
[[ -r /vendor/lib64/egl/libGLES_mali.so && -r /linkerconfig/ld.config.txt ]] || {
    echo 'Mali SPHAL or Android linker configuration is not visible; check proot-distro mounts' >&2
    exit 2
}
[[ -S /tmp/.X11-unix/X0 ]] || { echo 'Start Termux:X11 :0 before entering the guest' >&2; exit 2; }
if [[ $build_kde == --kde ]]; then
    # shellcheck source=/dev/null
    . /etc/os-release
    [[ $VERSION_ID == 26.04 ]] || { echo 'The KDE build requires Ubuntu 26.04' >&2; exit 2; }
fi

export DEBIAN_FRONTEND=noninteractive TZ=Etc/UTC
apt-get update
# Keep the compiler dependencies aligned with build/Dockerfile.arm64.
apt-get install -y --no-install-recommends \
    autoconf automake bison build-essential ca-certificates clang cmake flex \
    freeglut3-dev gettext git glslang-tools libdrm-dev libelf-dev libexpat1-dev libgbm-dev \
    libgl-dev libgles-dev libglu1-mesa-dev libtool libvulkan-dev \
    libwayland-bin libwayland-dev libwayland-egl-backend-dev \
    libx11-dev libx11-xcb-dev libxdamage-dev libxfixes-dev libxrandr-dev \
    libxxf86vm-dev libxcb-dri2-0-dev libxcb-dri3-dev libxcb-glx0-dev \
    libxcb-present-dev libxcb-randr0-dev libxcb-shm0-dev libxcb-sync-dev \
    libxcb-xkb-dev libxcb-xfixes0-dev libxkbcommon-dev libxkbcommon-x11-dev \
    libxshmfence-dev libzstd-dev mesa-utils meson ninja-build ocl-icd-opencl-dev \
    pkg-config python3 python3-mako python3-packaging python3-yaml \
    vulkan-tools vkmark wayland-protocols wayland-utils xz-utils

source_field() {
    python3 - "$lock" "$1" "$2" <<'PY'
import json
import sys
with open(sys.argv[1], encoding="utf-8") as handle:
    print(json.load(handle)["sources"][sys.argv[2]][sys.argv[3]])
PY
}

source_checkout() {
    local name=$1 dir=$2 url=$3 rev=$4
    if [[ ! -e $dir ]]; then
        git clone "$url" "$dir"
        git -C "$dir" checkout --detach "$rev"
    fi
    [[ -d $dir/.git ]] || { printf 'Not a Git checkout: %s\n' "$dir" >&2; exit 2; }
    [[ $(git -C "$dir" remote get-url origin) == "$url" &&
       $(git -C "$dir" rev-parse HEAD) == "$(git -C "$dir" rev-parse "$rev^{commit}")" ]] || {
        printf 'Existing checkout has a different source or revision: %s\n' "$dir" >&2
        exit 2
    }
}

apply_patches() {
    local dir=$1 marker=$2 patch fingerprint=$2-diff step number=0 digest
    shift 2
    if [[ -f $dir/$fingerprint ]]; then
        [[ $(<"$dir/$fingerprint") == "$(git -C "$dir" diff --binary | sha256sum | cut -d' ' -f1)" ]] || {
            printf 'Existing checkout changed since setup: %s\n' "$dir" >&2
            exit 2
        }
        for patch in "$@"; do
            ((number += 1))
            step=$dir/$marker-step-$number
            digest=$(sha256sum "$patch" | cut -d' ' -f1)
            [[ -f $step && $(<"$step") == "$digest" ]] || {
                printf 'Patch set changed since setup: %s\n' "$patch" >&2
                exit 2
            }
        done
        return
    fi
    if [[ ! -f $dir/$marker ]]; then
        [[ -z $(git -C "$dir" status --porcelain) ]] || {
            printf 'Existing checkout has unrecognized edits: %s\n' "$dir" >&2
            exit 2
        }
        printf '%s\n' "$(git -C "$dir" rev-parse HEAD)" > "$dir/$marker"
    fi
    [[ $(<"$dir/$marker") == "$(git -C "$dir" rev-parse HEAD)" ]] || {
        printf 'Setup marker does not match source revision: %s\n' "$dir" >&2
        exit 2
    }
    for patch in "$@"; do
        ((number += 1))
        digest=$(sha256sum "$patch" | cut -d' ' -f1)
        step=$dir/$marker-step-$number
        if [[ -f $step ]]; then
            [[ $(<"$step") == "$digest" ]] || {
                printf 'Patch changed since this checkout was prepared: %s\n' "$patch" >&2
                exit 2
            }
            continue
        fi
        git -C "$dir" apply --check "$patch"
        git -C "$dir" apply "$patch"
        printf '%s\n' "$digest" > "$step"
    done
    git -C "$dir" diff --check
    git -C "$dir" diff --binary | sha256sum | cut -d' ' -f1 > "$dir/$fingerprint"
}

declare -A source_dirs=(
    [libhybris]=libhybris
    [android_headers]=android-headers-30
    [mali_termux_wsi]=Mali_Termux-WSI
    [vulkan_headers]=Vulkan-Headers
    [spirv_cross]=SPIRV-Cross
)
for name in libhybris android_headers mali_termux_wsi vulkan_headers spirv_cross; do
    source_checkout "$name" "$HOME/${source_dirs[$name]}" \
        "$(source_field "$name" url)" "$(source_field "$name" revision)"
done

apply_patches "$HOME/libhybris" .proot-sphal-setup \
    "$repo"/patches/libhybris/*.patch
apply_patches "$HOME/Mali_Termux-WSI" .proot-sphal-setup \
    "$repo"/patches/mali-termux-wsi/0015-*.patch \
    "$repo"/patches/mali-termux-wsi/0016-*.patch

spv=$HOME/.local/spirv-cross
cmake -S "$HOME/SPIRV-Cross" -B "$HOME/SPIRV-Cross/build-proot" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$spv" \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSPIRV_CROSS_CLI=OFF \
    -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_STATIC=ON
cmake --build "$HOME/SPIRV-Cross/build-proot" --parallel "$jobs"
cmake --install "$HOME/SPIRV-Cross/build-proot"

android_libs=/system/lib64:/system_ext/lib64:/product/lib64
android_libs+=:/vendor/lib64:/vendor/lib64/egl:/vendor/lib64/hw
android_libs+=:/odm/lib64:/apex/com.android.runtime/lib64/bionic
cd "$HOME/libhybris/hybris"
./autogen.sh
./configure --prefix=/opt/proot-sphal --libdir=/opt/proot-sphal/lib \
    --with-android-headers="$HOME/android-headers-30" \
    --with-default-hybris-ld-library-path="$android_libs" \
    --enable-arch=arm64 --enable-mali-quirks --enable-property-cache \
    --enable-experimental --enable-relocatable-runtime --disable-debug
make -C common -j"$jobs"
make -C hardware -j"$jobs"
make -C common install
make -C hardware install

common_flags="-O2 -g0 -Wall -fPIC -D_LARGEFILE64_SOURCE"
common_flags+=" -include $HOME/android-headers-30/android/log.h"
common_flags+=" -I$HOME/Vulkan-Headers/include -I$HOME/android-headers-30 -I$spv/include"
CFLAGS="$common_flags" CXXFLAGS="$common_flags" \
LDFLAGS="-L$spv/lib -Wl,-z,noexecstack" \
    make -C "$HOME/Mali_Termux-WSI" -j"$jobs" GLIBC=1 TARGET=aarch64-linux-gnu \
        PREFIX=/usr SCANNER=/usr/bin/wayland-scanner BUILD=build-guest \
        vulkan gbm drm gles gles1 egl gl glu glut glfw cl vg \
        build-guest/bc_glsl/stamp

shader_dir=$HOME/Mali_Termux-WSI/API/Vulkan/bc_shaders
install -d "$shader_dir"
export shader_dir
# Variables expand in the child shell.
# shellcheck disable=SC2016
printf '%s\0' "$HOME"/Mali_Termux-WSI/build-guest/bc_glsl/*.comp |
    xargs -0 -n1 -P "$jobs" sh -ec '
        shader=$1
        name=${shader##*/}
        output=$shader_dir/${name%.comp}.spv
        glslangValidator -V --target-env vulkan1.1 "$shader" -o "$output" >/dev/null
        spirv-opt -O "$output" -o "$output.opt"
        mv "$output.opt" "$output"
        spirv-val "$output"
    ' sh

out=$HOME/Mali_Termux-WSI/build-guest
zenfox=/opt/proot-sphal/lib/zenfox
zenfox_drm=/opt/proot-sphal/lib/zenfox-drm
zenfox_opencl=/opt/proot-sphal/lib/zenfox-opencl
install -d /opt/proot-sphal/bin "$zenfox" "$zenfox_drm" "$zenfox_opencl"
# Keep optional shims out of the default loader path; older installs had them here.
rm -f "$zenfox/libdrm.so" "$zenfox/libdrm.so.2" "$zenfox/libOpenCL.so" "$zenfox/libOpenCL.so.1"
install -m 0755 "$repo/scripts/proot-sphal-run" /opt/proot-sphal/bin/
install -m 0755 "$repo/scripts/proot-wayland-run" /opt/proot-sphal/bin/
for lib in libvulkan.so.1 libgbm.so.1 libGLESv2.so.2 libGLESv1_CM.so.1 \
    libEGL.so.1 libGL.so.1 libGLU.so.1 libglut.so.3 libglfw.so.3 \
    libOpenVG.so.1; do
    install -m 0755 "$out/$lib" "$zenfox/"
done
for lib in libdrm.so.2; do
    install -m 0755 "$out/$lib" "$zenfox_drm/"
done
ln -sfn libdrm.so.2 "$zenfox_drm/libdrm.so"
install -m 0755 "$out/libOpenCL.so.1" "$zenfox_opencl/"
ln -sfn libOpenCL.so.1 "$zenfox_opencl/libOpenCL.so"
for link in \
    libvulkan.so:libvulkan.so.1 libgbm.so:libgbm.so.1 \
    libGLESv2.so:libGLESv2.so.2 libGLESv3.so:libGLESv2.so.2 \
    libGLESv3.so.3:libGLESv2.so.2 libGLESv1_CM.so:libGLESv1_CM.so.1 \
    libEGL.so:libEGL.so.1 libGL.so:libGL.so.1 libGLX.so:libGL.so.1 \
    libGLX.so.0:libGL.so.1 libGLU.so:libGLU.so.1 libglut.so:libglut.so.3 \
    libglfw.so:libglfw.so.3 \
    libOpenVG.so:libOpenVG.so.1; do
    ln -sfn "${link#*:}" "$zenfox/${link%%:*}"
done
install -d /opt/proot-sphal/share/zenfox/bc_shaders
install -m 0644 "$HOME"/Mali_Termux-WSI/API/Vulkan/bc_shaders/*.spv \
    /opt/proot-sphal/share/zenfox/bc_shaders/

if [[ $build_kde == --kde ]]; then
    apt-get install -y plasma-desktop plasma-session-x11 kwin-x11 dbus-x11 xterm
    printf 'Types: deb-src\nURIs: http://ports.ubuntu.com/ubuntu-ports/\nSuites: %s %s-updates %s-backports %s-security\nComponents: main universe restricted multiverse\nSigned-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg\n' \
        "$VERSION_CODENAME" "$VERSION_CODENAME" "$VERSION_CODENAME" "$VERSION_CODENAME" \
        > /etc/apt/sources.list.d/kwin-build-debsrc.sources
    apt-get update
    apt-get build-dep -y kwin-x11

    source_checkout mali-kwin "$HOME/Mali_Termux-WSI-kwin" \
        https://github.com/SaicharanKandukuri/Mali_Termux-WSI.git \
        ed335b6ce33a2db973687a76953e59742f6a9c4e
    apply_patches "$HOME/Mali_Termux-WSI-kwin" .proot-sphal-kde \
        "$repo"/patches/mali-kwin/*.patch
    CFLAGS="$common_flags" CXXFLAGS="$common_flags" \
    LDFLAGS="-L$spv/lib -Wl,-z,noexecstack" \
        make -C "$HOME/Mali_Termux-WSI-kwin" -j"$jobs" GLIBC=1 TARGET=aarch64-linux-gnu \
            PREFIX=/usr SCANNER=/usr/bin/wayland-scanner BUILD=build-guest gl egl

    source_checkout kwin-x11 "$HOME/kwin-x11-tfp" \
        https://github.com/KDE/kwin-x11.git v6.6.4
    apply_patches "$HOME/kwin-x11-tfp" .proot-sphal-setup \
        "$repo"/patches/kwin-x11/*.patch
    cmake -S "$HOME/kwin-x11-tfp" -B "$HOME/kwin-x11-tfp/build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
        -DBUILD_TESTING=OFF -DKWIN_BUILD_KCMS=OFF
    cmake --build "$HOME/kwin-x11-tfp/build" --target kwin_x11 --parallel "$jobs"
    install -m 0755 "$repo/scripts/launch-kde.sh" "$repo/scripts/launch-kwin.sh" /opt/proot-sphal/bin/
fi

cat <<'EOF'

Build finished. In the guest, with the matching Termux:X11 Android app open:
  export DISPLAY=:0
  /opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so glxinfo -B
  /opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so glxgears -fullscreen

For Vulkan, choose your readable /vendor/lib64/hw/vulkan*.so HAL, then run:
  MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so /opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so vkmark --fullscreen --winsys xcb --present-mode fifo

For Wayland clients, start a compositor inside the guest first (for example
weston --backend=x11-backend.so), then:
  /opt/proot-sphal/bin/proot-wayland-run /vendor/lib64/egl/libGLES_mali.so wayland-info
See docs/WAYLAND.md for the nested-Weston test recipe.

If the Mali loader reports a missing library in a vendor subdirectory, export
HYBRIS_EXTRA_LIB_DIRS=/vendor/lib64/<your-device-subdirectory> and retry.
EOF

if [[ $build_kde == --kde ]]; then
    cat <<'EOF'

KDE candidate build finished. Install the matching fork APK and Termux .deb
from docs/KDE_X11.md before launching this guest session:
  /opt/proot-sphal/bin/launch-kde.sh

Wait for Plasma to finish loading, then check KWin's OpenGL renderer with
`qdbus6 org.kde.KWin /KWin supportInformation` in another guest shell.
EOF
fi

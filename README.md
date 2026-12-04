# proot-sphal

Build and run ZenFox's Mali graphics shims inside an AArch64 Ubuntu PRoot guest
with stock Termux:X11. This manual path uses the qualified
`/vendor/lib64/egl/libGLES_mali.so` profile and exact source revisions. Other
vendor layouts may need extra library paths or source changes and new qualification.

It builds EGL, GLES, desktop GL/GLX, Vulkan, and a direct OpenCL 1.0 shim. It
does not build the deferred fake-DRM/DRI work, patch Termux:X11, or copy
proprietary vendor files.

## Termux

Install the stock X11 package, create the Ubuntu guest if needed, start X11,
and enter the guest. `proot-distro` supplies the Android partition mounts;
`--shared-tmp` exposes the X socket.
Install and open the matching Termux:X11 **Android app** as well; the Termux
package alone cannot show a display. For the baseline, use the
[official nightly APK](https://github.com/termux/termux-x11/releases/tag/nightly).
For KDE, use the matching fork APK and Termux package in
[the KDE guide](docs/KDE_X11.md), not the stock pair. For a short launch and
verification guide after setup, see [Using KDE from Termux](docs/TERMUX_KDE_USAGE.md).

```bash
pkg install -y x11-repo
pkg install -y proot-distro termux-x11-nightly
proot-distro install ubuntu
termux-x11 :0 -ac -noreset &
for i in $(seq 1 30); do
  test -S "$TMPDIR/.X11-unix/X0" && break
  sleep 1
done
test -S "$TMPDIR/.X11-unix/X0"
proot-distro login --shared-tmp ubuntu
```

## Ubuntu: rerunnable setup

Run this in a fresh AArch64 Ubuntu guest. The script installs dependencies,
reuses pinned source directories when they already match, resumes its own
patches, builds the ZenFox and libhybris stack, and prints the launch commands.
It stops rather than overwriting an unrelated checkout. For KDE, confirm
`/etc/os-release` says Ubuntu 26.04, install the matching Termux:X11 fork first,
and add `--kde` to the final command. The KDE source build remains a candidate,
not a qualified fresh-install result.

```bash
cd "$HOME"
apt-get update && apt-get install -y git ca-certificates
if [ ! -d proot-sphal/.git ]; then
  git clone --branch add-missing-support https://github.com/SaicharanKandukuri/proot-sphal.git
fi
bash proot-sphal/scripts/setup-guest.sh
# For the experimental KDE build instead: bash proot-sphal/scripts/setup-guest.sh --kde
```

If the setup fails, fix the reported missing path, dependency, or source
mismatch and run the same command again. An existing checkout with edits not
made by this script is deliberately left untouched.

## Ubuntu: manual build reference

<details>
<summary>Show individual build commands</summary>

The following block is intended for a clean Ubuntu guest. It checks the
required device paths, installs build dependencies, fetches every pinned
source, applies only the qualified patches, and runs GL/GLX plus the focused
OpenCL probe. Vulkan runs automatically when the example HAL path is readable;
otherwise the block prints the HAL candidates for you to select.
If the loader reports a dependency in a vendor subdirectory such as
`/vendor/lib64/mt6853`, export `HYBRIS_EXTRA_LIB_DIRS` with that directory
before running the block. The launcher appends it to its normal search path.

```bash
set -euo pipefail
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
export DEBIAN_FRONTEND=noninteractive TZ=Etc/UTC

test -r /vendor/lib64/egl/libGLES_mali.so
test -r /linkerconfig/ld.config.txt
test -S /tmp/.X11-unix/X0

apt-get update
apt-get install -y autoconf automake bison build-essential ca-certificates \
  clang cmake flex gettext git libgl-dev libgles-dev libtool libvulkan-dev \
  libwayland-bin libwayland-dev libwayland-egl-backend-dev \
  libxcb-dri3-dev libxcb-present-dev libxcb-shm0-dev mesa-utils ninja-build \
  ocl-icd-opencl-dev pkg-config vulkan-tools wayland-protocols vkmark

cd "$HOME"
git clone --branch add-missing-support https://github.com/SaicharanKandukuri/proot-sphal.git

git clone https://github.com/Linux-on-droid/android-headers-30.git
git -C android-headers-30 checkout --detach \
  a6261c5cce8e945868b68318e867e382dea4bffd

git clone https://github.com/libhybris/libhybris.git
git -C libhybris checkout --detach \
  7079712a42ea2754adf747e70c6cc75764c8596e

git clone https://github.com/KhronosGroup/Vulkan-Headers.git
git -C Vulkan-Headers checkout --detach \
  d277a0a3cda9c682708c93279f0c72cd6b0ae3f3

git clone https://github.com/KhronosGroup/SPIRV-Cross.git
git -C SPIRV-Cross checkout --detach \
  78b75e2d99ccf038fd525ba1effad3ebe7b6aeb4

git clone https://github.com/ZenFox3/Mali_Termux-WSI.git
git -C Mali_Termux-WSI checkout --detach \
  709d2e2d0b334aa4f97fb1a93b9d3fad30eaed89

# ZenFox GL needs this pinned SPIRV-Cross C API and its static libraries.
spv="$HOME/.local/spirv-cross"
cmake -S "$HOME/SPIRV-Cross" -B "$HOME/SPIRV-Cross/build-proot" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$spv" \
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DSPIRV_CROSS_CLI=OFF \
  -DSPIRV_CROSS_ENABLE_TESTS=OFF \
  -DSPIRV_CROSS_SHARED=OFF \
  -DSPIRV_CROSS_STATIC=ON
cmake --build "$HOME/SPIRV-Cross/build-proot" --parallel 2
cmake --install "$HOME/SPIRV-Cross/build-proot"

# Build libhybris with the qualified bridge patches.
repo="$HOME/proot-sphal"
cd "$HOME/libhybris"
for patch in \
  0001-complete-locale-and-ui-compatibility.patch \
  0002-support-relocatable-runtime-linking.patch \
  0003-isolate-android-q-tls-in-static-reserve.patch \
  0004-redirect-raw-bionic-thread-pointer-reads.patch; do
  git apply --check "$repo/patches/libhybris/$patch"
  git apply "$repo/patches/libhybris/$patch"
done
git diff --check

cd hybris
./autogen.sh
android_libs=/system/lib64:/system_ext/lib64:/product/lib64
android_libs+=:/vendor/lib64:/vendor/lib64/egl:/vendor/lib64/hw
android_libs+=:/odm/lib64:/apex/com.android.runtime/lib64/bionic
./configure \
  --prefix=/opt/proot-sphal \
  --libdir=/opt/proot-sphal/lib \
  --with-android-headers="$HOME/android-headers-30" \
  --with-default-hybris-ld-library-path="$android_libs" \
  --enable-arch=arm64 \
  --enable-mali-quirks \
  --enable-property-cache \
  --enable-experimental \
  --enable-relocatable-runtime \
  --disable-debug
make -C common -j2
make -C hardware -j2
make -C common install
make -C hardware install

# Apply the qualified ZenFox allowlist. Do not apply deferred patches 0009-0011.
cd "$HOME/Mali_Termux-WSI"
for patch in \
  0001-build-gl-shims-for-glibc.patch \
  0002-match-fallback-pixmap-depth-to-window.patch \
  0003-include-stdio-for-wayland-server.patch \
  0004-use-standard-vulkan-gipa-field.patch \
  0005-fix-glfw-default-context-and-header-path.patch \
  0006-reset-native-display-cache-after-terminate.patch \
  0007-version-gles-library-sonames.patch \
  0008-port-gbm-ahb-to-glibc-hybris.patch \
  0012-port-opencl-baseline-to-glibc.patch; do
  git apply --check "$repo/patches/mali-termux-wsi/$patch"
  git apply "$repo/patches/mali-termux-wsi/$patch"
done
git diff --check

common_flags="-O2 -g0 -Wall -fPIC -D_LARGEFILE64_SOURCE"
common_flags+=" -include $HOME/android-headers-30/android/log.h"
common_flags+=" -I$HOME/Vulkan-Headers/include"
common_flags+=" -I$HOME/android-headers-30 -I$spv/include"
CFLAGS="$common_flags" CXXFLAGS="$common_flags" \
LDFLAGS="-L$spv/lib -Wl,-z,noexecstack" \
  make -j2 GLIBC=1 TARGET=aarch64-linux-gnu PREFIX=/usr \
    SCANNER=/usr/bin/wayland-scanner BUILD=build-guest \
    vulkan gles egl gl cl

# Keep the manual build in place and point the launcher at it.
out="$HOME/Mali_Termux-WSI/build-guest"
sphal=/vendor/lib64/egl/libGLES_mali.so
install -Dm755 "$repo/scripts/proot-sphal-run" \
  /opt/proot-sphal/bin/proot-sphal-run
cc -std=c11 -O2 "$repo/probes/opencl-baseline.c" \
  -L"$out" -lOpenCL -ldl -pthread -o "$HOME/opencl-baseline"

run_mali() {
  LD_LIBRARY_PATH="$out${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    /opt/proot-sphal/bin/proot-sphal-run "$sphal" "$@"
}

DISPLAY=:0 run_mali glxinfo -B
OPENCL_SHIM_EXPECTED="$out/libOpenCL.so.1" \
  run_mali "$HOME/opencl-baseline"

# Vulkan HAL names vary. Replace this value if the file is not readable.
find /vendor/lib64/hw /odm/lib64/hw -maxdepth 1 -name 'vulkan*.so' -print \
  2>/dev/null || true
vulkan_hal=/vendor/lib64/hw/vulkan.mali.so
if test -r "$vulkan_hal"; then
  DISPLAY=:0 MALI_ICD_LIB="$vulkan_hal" \
    run_mali vulkaninfo --summary
  DISPLAY=:0 MALI_ICD_LIB="$vulkan_hal" \
    run_mali vkmark --fullscreen --winsys xcb --present-mode fifo

  # Optional uncapped producer throughput, not physical display FPS.
  DISPLAY=:0 VULKAN_NOVSYNC=1 MALI_ICD_LIB="$vulkan_hal" \
    run_mali vkmark --fullscreen --winsys xcb --present-mode immediate
else
  printf 'Set vulkan_hal to one of the paths listed above, then run Vulkan.\n'
fi

# Keep the blocking visible demo last.
DISPLAY=:0 run_mali glxgears -fullscreen -info
```

</details>

[Architecture](docs/ARCHITECTURE.md) ·
[Qualification](docs/QUALIFICATION.md) ·
[KDE Plasma X11 checkpoint](docs/KDE_X11.md) ·
[Vulkan and exhaustive build details](docs/VULKAN.md) ·
[Third-party notices](THIRD_PARTY_NOTICES.md)

# proot-sphal

Run [ZenFox's Mali graphics shims](https://github.com/ZenFox3/Mali_Termux-WSI)
in an AArch64 glibc guest on Android. The build includes EGL, GLES, GL/GLX,
Vulkan, OpenVG, GLU, GLUT, GLFW, GBM, a kernel-less DRM render node, and an
opt-in OpenCL 1.0 shim. Media apps use the guest's system OpenCL by default.
It does not ship vendor libraries or the experimental DRI/VA work.

The current launcher expects a readable
`/vendor/lib64/egl/libGLES_mali.so` and Android's
`/linkerconfig/ld.config.txt`. Other vendor layouts need adaptation.

## Projects used

| Project | Why it is used |
| --- | --- |
| [ZenFox3/Mali_Termux-WSI](https://github.com/ZenFox3/Mali_Termux-WSI) | Provides the graphics API shims and window-system integration. |
| [libhybris/libhybris](https://github.com/libhybris/libhybris) | Lets glibc programs load Android's Bionic-based vendor libraries. |
| [Linux-on-droid/android-headers-30](https://github.com/Linux-on-droid/android-headers-30) | Supplies Android headers needed to build the bridge. |
| [KhronosGroup/Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Supplies Vulkan API definitions for the build. |
| [KhronosGroup/SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | Supplies shader translation used by the Vulkan shim. |

## Prebuilt runtime

Download `proot-sphal-aarch64-<commit>` from a successful
[Artifacts workflow run](https://github.com/SaicharanKandukuri/proot-sphal/actions/workflows/artifacts.yml).
Inside your Linux guest, unpack the downloaded ZIP and install its archive:

```sh
unzip proot-sphal-aarch64-*.zip
sha256sum -c SHA256SUMS
tar -xJf proot-sphal-aarch64.tar.xz -C /
```

The archive installs under `/opt/proot-sphal`; it does not include Android
vendor libraries. To build from source instead, follow the steps below.

## Termux and Ubuntu

Install the [Termux:X11 Android app](https://github.com/termux/termux-x11/releases/tag/nightly)
as well as its Termux package. Use an existing AArch64 Ubuntu container, or
run `proot-distro install ubuntu` first.

In Termux:

```sh
pkg install x11-repo
pkg install proot-distro termux-x11-nightly
termux-x11 :0 -ac -noreset &
proot-distro login --shared-tmp ubuntu
```

Open the Termux:X11 Android app to see the display. Inside Ubuntu, build the
pinned guest runtime:

```sh
apt update && apt install -y git ca-certificates
git clone --branch add-missing-support https://github.com/SaicharanKandukuri/proot-sphal.git
bash proot-sphal/scripts/setup-guest.sh
```

The setup script installs Ubuntu build dependencies and builds the runtime
under `/opt/proot-sphal`.

Start a new guest command with the runtime:

```sh
export DISPLAY=:0
/opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so glxinfo -B
```

For Vulkan, set `MALI_ICD_LIB` to your readable `/vendor` or `/odm` HAL and
run an XCB application through the same launcher. See [Vulkan](docs/VULKAN.md)
for the command and present-mode choices.

For Wayland, start a compositor inside the guest and launch clients with
`proot-wayland-run`, which sets `XDG_RUNTIME_DIR` and `WAYLAND_DISPLAY` for
you. Compositors are not packaged. See [Wayland](docs/WAYLAND.md) for the
nested-Weston test recipe and the current limitations.

## Use fake-chroot-ng instead of PRoot

[fake-chroot-ng](https://github.com/sylirre/fake-chroot-ng) can enter the
same already-installed `proot-distro` rootfs from Termux. Build its pinned
AArch64 binary in Termux:

```sh
pkg install clang make git
git clone https://github.com/sylirre/fake-chroot-ng.git
git -C fake-chroot-ng checkout --detach 869c42b705e889a487a9503e219fedfab71f4d88
make -C fake-chroot-ng -j"$(nproc)"
```

With Termux:X11 running, start the existing Ubuntu rootfs:

```sh
rootfs="$PREFIX/var/lib/proot-distro/containers/ubuntu/rootfs"
fake-chroot-ng/build/chroot-ng -u -l -R -w /root \
  -b /system:/system -b /vendor:/vendor -b /apex:/apex \
  -b /linkerconfig:/linkerconfig \
  -b "$PREFIX/tmp/.X11-unix:/tmp/.X11-unix" \
  -E HOME=/root -E DISPLAY=:0 \
  "$rootfs" /bin/bash --login
```

`-l` handles `proot-distro` hardlinks; `-R` enables SVC rewriting for
compiler-heavy sessions. Add bind pairs for `/system_ext`, `/product` or
`/odm` if your vendor libraries use them. Older `proot-distro` installs
may keep Ubuntu at `$PREFIX/var/lib/proot-distro/installed-rootfs/ubuntu`.

The build and launch commands inside Ubuntu are the same under either
backend. fake-chroot-ng is experimental and is not a security sandbox.

## Manual build on another glibc distro

On Debian/Ubuntu, install these packages; use their equivalents on other
glibc distros:

```sh
apt update
apt install -y autoconf automake bison build-essential ca-certificates clang cmake flex \
  freeglut3-dev gettext git glslc libdrm-dev libelf-dev libexpat1-dev libgbm-dev \
  libgl-dev libgles-dev libglu1-mesa-dev libtool libvulkan-dev \
  libwayland-bin libwayland-dev libwayland-egl-backend-dev \
  libx11-dev libx11-xcb-dev libxdamage-dev libxfixes-dev libxrandr-dev \
  libxxf86vm-dev libxcb-dri2-0-dev libxcb-dri3-dev libxcb-glx0-dev \
  libxcb-present-dev libxcb-randr0-dev libxcb-shm0-dev libxcb-sync-dev \
  libxcb-xkb-dev libxcb-xfixes0-dev libxkbcommon-dev libxkbcommon-x11-dev \
  libxshmfence-dev libzstd-dev ninja-build ocl-icd-opencl-dev pkg-config \
  python3 python3-mako python3-packaging python3-yaml wayland-protocols
```

In a fresh guest, clone the [pinned sources](build/source-lock.json):

```sh
cd "$HOME"
git clone --branch add-missing-support https://github.com/SaicharanKandukuri/proot-sphal.git
git clone https://github.com/libhybris/libhybris.git
git -C libhybris checkout --detach 7079712a42ea2754adf747e70c6cc75764c8596e
git clone https://github.com/Linux-on-droid/android-headers-30.git
git -C android-headers-30 checkout --detach a6261c5cce8e945868b68318e867e382dea4bffd
git clone https://github.com/SaicharanKandukuri/Mali_Termux-WSI.git
git -C Mali_Termux-WSI checkout --detach 2904e199a00b794fc6ed3f1512d943d44b62df4c
git clone https://github.com/KhronosGroup/Vulkan-Headers.git
git -C Vulkan-Headers checkout --detach d277a0a3cda9c682708c93279f0c72cd6b0ae3f3
git clone https://github.com/KhronosGroup/SPIRV-Cross.git
git -C SPIRV-Cross checkout --detach 78b75e2d99ccf038fd525ba1effad3ebe7b6aeb4
```

Then build:

```sh
repo="$HOME/proot-sphal"
spv="$HOME/.local/spirv-cross"
jobs=$(nproc)

cmake -S "$HOME/SPIRV-Cross" -B "$HOME/SPIRV-Cross/build-proot" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$spv" \
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSPIRV_CROSS_CLI=OFF \
  -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_STATIC=ON
cmake --build "$HOME/SPIRV-Cross/build-proot" --parallel "$jobs"
cmake --install "$HOME/SPIRV-Cross/build-proot"

git -C "$HOME/libhybris" apply "$repo"/patches/libhybris/000*.patch
cd "$HOME/libhybris/hybris"
./autogen.sh
android_libs=/system/lib64:/system_ext/lib64:/product/lib64
android_libs+=:/vendor/lib64:/vendor/lib64/egl:/vendor/lib64/hw
android_libs+=:/odm/lib64:/apex/com.android.runtime/lib64/bionic
./configure --prefix=/opt/proot-sphal --libdir=/opt/proot-sphal/lib \
  --with-android-headers="$HOME/android-headers-30" \
  --with-default-hybris-ld-library-path="$android_libs" \
  --enable-arch=arm64 --enable-mali-quirks --enable-property-cache \
  --enable-experimental --enable-relocatable-runtime --disable-debug
make -C common -j"$jobs" && make -C hardware -j"$jobs"
make -C common install && make -C hardware install

git -C "$HOME/Mali_Termux-WSI" apply \
  "$repo"/patches/mali-termux-wsi/0015-rebase-glibc-stack-on-wayland-wsi.patch
git -C "$HOME/Mali_Termux-WSI" apply \
  "$repo"/patches/mali-termux-wsi/0016-fake-drm-on-wayland-wsi.patch
common_flags="-O2 -g0 -Wall -fPIC -D_LARGEFILE64_SOURCE"
common_flags+=" -include $HOME/android-headers-30/android/log.h"
common_flags+=" -I$HOME/Vulkan-Headers/include -I$HOME/android-headers-30 -I$spv/include"
CFLAGS="$common_flags" CXXFLAGS="$common_flags" \
LDFLAGS="-L$spv/lib -Wl,-z,noexecstack" \
  make -C "$HOME/Mali_Termux-WSI" -j"$jobs" GLIBC=1 TARGET=aarch64-linux-gnu \
  PREFIX=/usr SCANNER="$(command -v wayland-scanner)" BUILD=build-guest \
  vulkan gbm drm gles gles1 egl gl glu glut glfw cl vg bcshaders

install -Dm755 "$repo/scripts/proot-sphal-run" /opt/proot-sphal/bin/proot-sphal-run
install -Dm755 "$repo/scripts/proot-wayland-run" /opt/proot-sphal/bin/proot-wayland-run
install -d /opt/proot-sphal/lib/zenfox /opt/proot-sphal/share/zenfox/bc_shaders
cp -a "$HOME/Mali_Termux-WSI/build-guest"/lib*.so* /opt/proot-sphal/lib/zenfox/
install -d /opt/proot-sphal/lib/zenfox-drm
mv /opt/proot-sphal/lib/zenfox/libdrm.so* /opt/proot-sphal/lib/zenfox-drm/
ln -sfn libdrm.so.2 /opt/proot-sphal/lib/zenfox-drm/libdrm.so
install -d /opt/proot-sphal/lib/zenfox-opencl
mv /opt/proot-sphal/lib/zenfox/libOpenCL.so* /opt/proot-sphal/lib/zenfox-opencl/
ln -sfn libOpenCL.so.1 /opt/proot-sphal/lib/zenfox-opencl/libOpenCL.so
ln -sfn libGL.so.1 /opt/proot-sphal/lib/zenfox/libGLX.so
ln -sfn libGL.so.1 /opt/proot-sphal/lib/zenfox/libGLX.so.0
install -m644 "$HOME/Mali_Termux-WSI/API/Vulkan/bc_shaders/"*.spv \
  /opt/proot-sphal/share/zenfox/bc_shaders/
```

The manual target list includes the fake DRM render node and omits DRI/VA. If your distro uses
different library or scanner paths, adjust those paths, not the pinned
source revisions. [Qualification](docs/QUALIFICATION.md) records what has
actually been tested.

[Architecture](docs/ARCHITECTURE.md) ·
[Third-party notices](THIRD_PARTY_NOTICES.md)

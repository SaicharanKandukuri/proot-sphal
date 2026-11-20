# proot-sphal

## ZenFox OpenGL in proot-distro

ARM64 Android with Mali, the [Termux:X11 Android app](https://github.com/termux/termux-x11/releases/tag/nightly), and Termux.

### Termux — start X11 and enter Ubuntu

```sh
pkg install -y x11-repo
pkg install -y proot-distro termux-x11-nightly
proot-distro install ubuntu:24.04 --name mali-test
termux-x11 :0 &
am start -n com.termux.x11/com.termux.x11.MainActivity
proot-distro login --shared-tmp mali-test
```

### Ubuntu — build the WSI shims

```sh
set -e
apt-get update
apt-get install -y ca-certificates git build-essential clang autoconf automake libtool \
  pkg-config bison flex gettext libxcb-dri3-dev libxcb-present-dev libgl-dev \
  libgles-dev libvulkan-dev mesa-utils

cd "$HOME"
git clone https://github.com/SaicharanKandukuri/proot-sphal.git
git clone https://github.com/ZenFox3/Mali_Termux-WSI.git
cd Mali_Termux-WSI
git checkout --detach 23e911ebc5a4a6452d1f829cbe00bb21793456e5
git apply "$HOME/proot-sphal/patches/mali-termux-wsi/0001-build-gl-shims-for-glibc.patch"
make -j2 GLIBC=1 TARGET=aarch64-linux-gnu BUILD=build-guest egl gles gl
```

### Ubuntu — build libhybris

```sh
cd "$HOME"
git clone https://github.com/Linux-on-droid/android-headers-30.git
git -C android-headers-30 checkout --detach a6261c5cce8e945868b68318e867e382dea4bffd
git clone https://github.com/libhybris/libhybris.git
cd libhybris
git checkout --detach 7079712a42ea2754adf747e70c6cc75764c8596e
git apply "$HOME"/proot-sphal/patches/libhybris/*.patch
cd hybris
./autogen.sh --prefix=/opt/proot-sphal --libdir=/opt/proot-sphal/lib \
  --with-android-headers="$HOME/android-headers-30" --enable-arch=arm64 \
  --enable-mali-quirks --enable-property-cache --enable-experimental \
  --enable-relocatable-runtime --disable-debug
make -C common -j2
make -C common install
install -Dm755 "$HOME/proot-sphal/scripts/proot-sphal-run" /opt/proot-sphal/bin/proot-sphal-run
```

### Ubuntu — run on display :0

```sh
run_mali() {
  DISPLAY=:0 LD_LIBRARY_PATH="$HOME/Mali_Termux-WSI/build-guest" \
    /opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so "$@"
}
test -r /vendor/lib64/egl/libGLES_mali.so
run_mali glxinfo -B
run_mali glxgears -info
```

[Vulkan build and prebuilt packages](docs/VULKAN.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)

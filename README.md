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
  libgles-dev libvulkan-dev libwayland-dev libwayland-egl-backend-dev \
  wayland-protocols cmake ninja-build mesa-utils

# Noble's packaged SPIRV-Cross lacks the C API used by this ZenFox revision.
cd "$HOME"
git clone https://github.com/KhronosGroup/SPIRV-Cross.git
cd SPIRV-Cross
git checkout --detach 78b75e2d99ccf038fd525ba1effad3ebe7b6aeb4
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr/local -DSPIRV_CROSS_SHARED=ON \
  -DSPIRV_CROSS_STATIC=OFF -DSPIRV_CROSS_CLI=OFF -DSPIRV_CROSS_ENABLE_TESTS=OFF \
  -DSPIRV_CROSS_ENABLE_HLSL=OFF -DSPIRV_CROSS_ENABLE_MSL=OFF \
  -DSPIRV_CROSS_ENABLE_CPP=OFF -DSPIRV_CROSS_ENABLE_REFLECT=OFF
cmake --build build -j2
cmake --install build
ldconfig

cd "$HOME"
git clone https://github.com/SaicharanKandukuri/proot-sphal.git
git clone https://github.com/ZenFox3/Mali_Termux-WSI.git
cd Mali_Termux-WSI
git checkout --detach 709d2e2d0b334aa4f97fb1a93b9d3fad30eaed89
git apply "$HOME"/proot-sphal/patches/mali-termux-wsi/*.patch
make -j2 GLIBC=1 TARGET=aarch64-linux-gnu PREFIX=/usr \
  SCANNER=/usr/bin/wayland-scanner BUILD=build-guest \
  SPV_LIBS='-L/usr/local/lib -Wl,-rpath,/usr/local/lib -lspirv-cross-c-shared' \
  egl gles gl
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

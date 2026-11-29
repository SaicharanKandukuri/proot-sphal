# proot-sphal

Reproducible AArch64 glibc packaging for the qualified ZenFox Mali targets:
Vulkan, GBM, GLES 1/2/3, EGL, desktop GL/GLX, GLU, GLUT, GLFW, and a direct
OpenCL 1.0 baseline. The package uses one launcher and does not bundle Android
vendor libraries, fake DRM/KMS, a DRI/VA driver, or a patched X server.

## Unified package

Build every production target from the pinned sources:

```sh
./scripts/build.sh out
```

The result is staged below `out/stage/opt/proot-sphal`. All ZenFox libraries
live in the private `lib/zenfox` directory; `proot-sphal-run` prepends that
directory and the libhybris bridge without modifying the guest globally.

The qualified Mali profile uses exactly
`/vendor/lib64/egl/libGLES_mali.so`. EGL/GLES/GL currently retain this path in
their ZenFox source; only OpenCL follows `HYBRIS_TLS_PRELOAD` dynamically. An
alternate GLES provider path therefore requires a source change and new device
qualification.

```sh
DISPLAY=:0 /opt/proot-sphal/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so glxinfo -B

/opt/proot-sphal/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so your-opencl-1.0-program
```

Vulkan additionally needs the device's readable HAL in `MALI_ICD_LIB`:

```sh
DISPLAY=:0 MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so vulkaninfo --summary
```

The Vulkan HAL path is device-specific. The launcher accepts only readable
absolute `/vendor` or `/odm` providers. It does not set `DISPLAY`.

Qualification covers separate target processes. Loading multiple ZenFox APIs
into one process or sharing objects between APIs has not been qualified.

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
for patch in \
  "$HOME"/proot-sphal/patches/mali-termux-wsi/000{1..8}-*.patch \
  "$HOME"/proot-sphal/patches/mali-termux-wsi/0012-*.patch; do
  git apply "$patch"
done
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

## Vulkan compatibility launcher

`proot-vulkan-x11-run` remains as a deprecated forwarding shim for the old
positional HAL contract. It forwards that HAL as both `MALI_ICD_LIB` and the
legacy TLS preload provider. New commands should use the unified form above.

```sh
DISPLAY=:0 /opt/proot-sphal/bin/proot-vulkan-x11-run \
  /vendor/lib64/hw/vulkan.mali.so vulkaninfo --summary

DISPLAY=:0 /opt/proot-sphal/bin/proot-vulkan-x11-run \
  /vendor/lib64/hw/vulkan.mali.so \
  vkmark --fullscreen --winsys xcb --present-mode fifo

DISPLAY=:0 VULKAN_NOVSYNC=1 /opt/proot-sphal/bin/proot-vulkan-x11-run \
  /vendor/lib64/hw/vulkan.mali.so \
  vkmark --fullscreen --winsys xcb --present-mode immediate
```

The HAL filename is device-specific. Immediate-mode `vkmark` reports producer
throughput, not physical display FPS.

[Architecture](docs/ARCHITECTURE.md) · [Qualification](docs/QUALIFICATION.md) ·
[Vulkan details](docs/VULKAN.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)

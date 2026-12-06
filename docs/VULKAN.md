# Vulkan on stock Termux:X11

This project builds ZenFox's pinned `Mali_Termux-WSI` source as part of one
AArch64 glibc graphics/compute package. Its `libvulkan.so.1` talks to the
Android Vulkan HAL through libhybris and provides XCB presentation through
AHardwareBuffer and standard DRI3. It targets stock Termux:X11; no private
server protocol, patched APK, sysvk ICD, Khronos loader, or external WSI layer
is used.

Proprietary vendor libraries are loaded from the running Android system and
are never included in the package.

## Prebuilt guest runtime

The **Artifacts** workflow publishes `proot-sphal-aarch64.tar.xz` and its
`SHA256SUMS`. It contains the guest runtime under `/opt/proot-sphal`, including
the ZenFox MIT license and this project's third-party notice.

Install stock Termux:X11 and start a PRoot guest with the shared X socket:

```sh
pkg install -y x11-repo
pkg install -y proot-distro termux-x11-nightly
cp /sdcard/Download/proot-sphal-aarch64.tar.xz "$HOME/"
termux-x11 :0 &
am start -n com.termux.x11/com.termux.x11.MainActivity
proot-distro login --shared-tmp --bind "$HOME:/mnt/termux-home" ubuntu
```

Inside the guest, install runtime dependencies and extract the artifact into a
separate candidate root. This does not replace an existing `/opt/proot-sphal`:

```sh
apt-get update
apt-get install -y libstdc++6 libx11-6 libxcb1 libxcb-dri3-0 libxcb-present0 \
  libxcb-randr0 libxcb-shm0 libxcb-xkb1 libxkbcommon0 libxkbcommon-x11-0 \
  libwayland-client0 libwayland-server0 vulkan-tools vkmark
candidate=/opt/proot-sphal-candidate
test ! -e "$candidate"
mkdir -p "$candidate"
tar -xJf /mnt/termux-home/proot-sphal-aarch64.tar.xz \
  -C "$candidate" --strip-components=2 opt/proot-sphal
```

## Build

Docker with ARM64 emulation or an ARM64 Docker host is required:

```sh
./scripts/build.sh out
```

The build fetches the exact revisions in `build/source-lock.json`, applies the
libhybris and the qualified Mali_Termux-WSI patches, builds the explicit target
set with `GLIBC=1`, Android 30 headers, the pinned Vulkan-Headers overlay, and
statically linked pinned SPIRV-Cross, then stages the package at
`out/stage/opt/proot-sphal`. Fake DRM and DRI targets are deliberately omitted.

## PRoot mounts

The guest needs the matching Android partitions, pseudo-filesystems, X socket,
and package:

```sh
proot \
  -r ROOTFS \
  -b /system -b /system_ext -b /product -b /vendor -b /odm -b /apex \
  -b /dev -b /proc -b /sys \
  -b /linkerconfig/ld.config.txt \
  -b X11_RUNTIME/.X11-unix:/tmp/.X11-unix \
  -b "$PWD/out/stage/opt/proot-sphal:/opt/proot-sphal-candidate" \
  /bin/bash
```

## Run

Use the qualified `/vendor/lib64/egl/libGLES_mali.so` preload profile and pass
the readable Vulkan HAL for the current device through `MALI_ICD_LIB`. The
unified launcher validates both paths and prepends the private ZenFox
directory. It does not set or require `DISPLAY`; X11 commands must provide it
themselves:

```sh
DISPLAY=:0 MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal-candidate/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so vulkaninfo --summary
```

The HAL filename is device-specific; inspect `/vendor/lib64/hw/vulkan*` rather
than assuming `vulkan.mali.so` exists.

Run the visible XCB gate and a serial lifecycle gate:

```sh
DISPLAY=:0 MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal-candidate/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so \
  /opt/proot-sphal-candidate/libexec/vulkan-xcb-present --frames 60

MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal-candidate/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so \
  /opt/proot-sphal-candidate/libexec/vulkan-thread-lifecycle 1 5
```

For isolated present-mode checks with the same XCB clear workload, use
`vulkan-xcb-present --frames 150 --hold-ms 0 --present-mode mailbox` or
`--present-mode immediate`. `VULKAN_NOVSYNC=1` overrides the requested mode
to immediate inside ZenFox; keep it unset when checking mailbox. The printed
FPS is application present-call throughput, not displayed frames.

Use fullscreen FIFO for qualified `vkmark` presentation:

```sh
DISPLAY=:0 MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal-candidate/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so \
  vkmark --fullscreen --winsys xcb --present-mode fifo
```

Immediate mode is useful only as an uncapped producer-throughput run:

```sh
DISPLAY=:0 VULKAN_NOVSYNC=1 \
  MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal-candidate/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so \
  vkmark --fullscreen --winsys xcb --present-mode immediate
```

Its reported rate is not physical display FPS.

For the source-built vkmark used in the XCB qualification, build
[`vkmark`](https://github.com/vkmark/vkmark) at
`83a128d65b1adddfacb4fa2e555a7e90817a7266` in an AArch64 Ubuntu 22.04
environment with `meson`, `ninja`, `libvulkan-dev`, `libglm-dev`,
`libassimp-dev`, `libxcb1-dev`, and `libxcb-icccm4-dev`:

```sh
git clone https://github.com/vkmark/vkmark.git
cd vkmark
git checkout --detach 83a128d65b1adddfacb4fa2e555a7e90817a7266
meson setup build -Dxcb=true -Dwayland=false -Dkms=false -Dbuildtype=release
ninja -C build -j"$(nproc)" src/vkmark src/xcb.so
DISPLAY=:0 MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal-candidate/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so \
  build/src/vkmark --winsys-dir=build/src --data-dir=data --winsys xcb \
  --fullscreen --present-mode mailbox -b cube:duration=5.0
```

Use `--present-mode immediate` for the uncapped comparison, or set
`VULKAN_NOVSYNC=1` with `--present-mode fifo` to check ZenFox's override.
The HAL filename and guest library availability are device-specific.

## Boundaries

- Rootless interop cannot bypass SELinux or inaccessible device nodes.
- Vendor libraries must match the running Android system.
- The current package targets Android Q or newer on AArch64.
- ZenFox keeps one global instance/device dispatch context per process. Serial
  lifecycle is tested; concurrent independent Vulkan lifecycles are not.
- `proot-vulkan-x11-run` is retained only for compatibility with the old
  positional-HAL command line and forwards to the unified launcher.
- Do not redistribute proprietary Android vendor binaries.

See [architecture](ARCHITECTURE.md), [qualification](QUALIFICATION.md), and the
[AOSP loader boundary](AOSP_LOADER_BOUNDARY.md).

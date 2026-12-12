# Wayland clients

Status: development, clients only. The packaged runtime can run Wayland clients
against a compositor that is already running inside the same guest. It does not
package a compositor, a display daemon, or an Android-side Wayland host.

## How it fits together

ZenFox's `libEGL` and `libvulkan` already contain Wayland WSI:

- `API/EGL/Scripts/wsi_wayland.c` presents through `zwp_linux_dmabuf_v1` and
  `wl_surface.frame`, using a private `wl_event_queue`.
- `API/Vulkan/Include/vulkan_wsi_x11.h` implements `VK_KHR_wayland_surface`
  with a `linux-dmabuf` zero-copy path and a `wl_shm` CPU fallback.

Both libraries link libwayland directly. The guest's own Wayland client
libraries open the compositor socket, so no bridge process or Android
permission is involved: only the dma-buf file descriptors cross the libhybris
boundary, and they are already ordinary fds.

`scripts/proot-wayland-run` prepares the session environment and then calls
`proot-sphal-run`. It does not start a compositor and does not unset `DISPLAY`,
so an application that supports both protocols can still fall back to X11.

## Prerequisites

Inside the guest, install the client-side runtime and a compositor for testing:

```sh
apt install -y weston wayland-utils vulkan-tools glmark2-wayland \
  libwayland-client0 libwayland-egl1 libwayland-cursor0
```

The runtime ships a kernel-less libdrm interposer. Opening `/dev/dri/card*` or
`/dev/dri/renderD*` returns a fake device backed by AHardwareBuffer, so
GBM/EGL dmabuf clients work without a kernel render node. It is opt-in:
set `PROOT_SPHAL_DRM=1` for a DRM/GBM client or compositor. Do not enable it
for ordinary clients; apps that link the real libdrm may fail on missing
symbols. The nodes are virtual, so they may not appear in `ls /dev/dri`.

The compositor and the client must share `XDG_RUNTIME_DIR`, and the socket must
exist before the launcher runs:

```sh
export XDG_RUNTIME_DIR=/tmp/wayland-runtime
export WAYLAND_DISPLAY=wayland-0
```

## Nested Weston on the X11 session

This is the Phase 0 harness from `udroid-app/docs/graphics/WAYLAND_RUNTIME_PLAN.md`.
Weston renders through the proven X11 EGL path, while every client inside it
uses the Wayland path under test, including Weston's dma-buf import.

```sh
export DISPLAY=:0
export XDG_RUNTIME_DIR=/tmp/wayland-runtime
export WAYLAND_DISPLAY=wayland-0
mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"

/opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so \
  weston --backend=x11-backend.so --socket="$WAYLAND_DISPLAY" \
  --width=1280 --height=720 --idle-time=0
```

In a second guest shell, run the smoke matrix:

```sh
export XDG_RUNTIME_DIR=/tmp/wayland-runtime
export WAYLAND_DISPLAY=wayland-0
/opt/proot-sphal/bin/proot-wayland-run /vendor/lib64/egl/libGLES_mali.so \
  sh scripts/wayland-smoke.sh
```

The smoke script checks `wayland-info`, `weston-simple-egl`, optional
`weston-simple-dmabuf-egl` (through the fake render node),
`vkcube --wsi wayland`, optional
`glmark2-es2-wayland`, GTK4, and mpv. Each case writes a log under `$OUT` and
times out instead of hanging.

For Vulkan, point the launcher at a readable Android Vulkan HAL:

```sh
MALI_ICD_LIB=/vendor/lib64/hw/vulkan.mali.so \
  /opt/proot-sphal/bin/proot-wayland-run /vendor/lib64/egl/libGLES_mali.so \
  vkcube --wsi wayland
```

## Current limitations

These are known gaps, not regressions relative to the X11 path:

- **No compositor is packaged.** KWin, Mutter, and Weston expect a DRM render
  node or a display backend. The packaged kernel-less `libdrm.so.2` fakes
  `/dev/dri/card*` and `renderD*` and backs buffers with AHardwareBuffer;
  `proot-wayland-run` enables it by default, and `PROOT_SPHAL_DRM=0` disables
  it. This covers dmabuf clients such as `weston-simple-dmabuf-egl`; it does
  not make a full KMS compositor work without a display backend.
- **AFBC versus linear.** The EGL dma-buf import passes no modifier and the
  Vulkan path can export an optimal-tiled AHardwareBuffer. A compositor that
  reads the buffer as linear shows corruption. Use `VULKAN_DMABUF=1` or
  `VULKAN_CPU=1` when testing Vulkan, and report EGL corruption with the
  compositor and GPU model.
- **No dmabuf feedback.** The shim binds `zwp_linux_dmabuf_v1` at version 3, so
  compositor format and modifier recommendations are not consumed yet.
- **No explicit sync.** Wayland presentation waits on the GPU fence on the
  submitting thread; there is no `linux-drm-syncobj-v1` timeline.
- **EGL has no `wl_shm` fallback.** A compositor without `linux-dmabuf`
  produces no EGL window. Vulkan does fall back.
- **OpenCL is opt-in.** Media clients resolve the guest's `libOpenCL` by
  default; set `PROOT_SPHAL_OPENCL=1` for the ZenFox 1.0 shim.

## Qualification

Record, per device and GPU:

- compositor name and version;
- `wayland-info` output;
- pass/fail per smoke case;
- whether the frame was visually correct or corrupted;
- the transport in use (`linux-dmabuf` or `wl_shm`), from the case log.

Add results to [Qualification](QUALIFICATION.md) with the device model and the
runtime artifact identity. A client that runs but presents corrupted pixels is
a failure for this matrix.

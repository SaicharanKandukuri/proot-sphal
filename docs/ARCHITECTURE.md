# Unified rootless Mali architecture

```text
Linux EGL / GLES / GL / GLU / GLUT / GLFW / GBM / OpenCL / Vulkan application
  -> /opt/proot-sphal/bin/proot-sphal-run
  -> private /opt/proot-sphal/lib/zenfox libraries
  -> patched libhybris embedded Android linker and isolated Bionic TLS
  -> qualified /vendor/lib64/egl/libGLES_mali.so profile
  -> optional explicit Android Vulkan HAL through MALI_ICD_LIB
  -> AHardwareBuffer / XCB / Wayland transport as selected by the API
```

The launcher prepends the private ZenFox and libhybris directories only for its
child process. The package has one runtime implementation plus the deprecated
Vulkan compatibility forwarding entry point and the Wayland session launcher;
neither sets `DISPLAY` to a value of its own, and neither replaces the guest's
system libraries. Vendor libraries are loaded from the
running Android system and remain subject to SELinux and device permissions.

No Mesa, Zink, Panfrost, DRI/VA driver, root access, patched display server,
or proprietary binary is part of the artifact. The packaged kernel-less
`libdrm.so.2` interposes `/dev/dri/*` and backs buffers with AHardwareBuffer so
a render node exists without a kernel DRM device; it is not a real KMS driver
and exposes no scanout hardware.

## Layer responsibilities

- **ZenFox private libraries** export the glibc API ABIs. Generated Wayland
  protocols are linked into the relevant libraries and are not installed as a
  separate runtime interface.
- **libhybris** loads the Bionic vendor graph from glibc without writing vendor
  TLS state into glibc's thread-control block.
- **Android Mali GLES SPHAL** is qualified at the exact
  `/vendor/lib64/egl/libGLES_mali.so` path. The current EGL/GLES/GL ZenFox
  sources still hardcode that path; only the OpenCL shim follows the launcher's
  `HYBRIS_TLS_PRELOAD` value. Alternate paths are not interchangeable without a
  source change and requalification.
- **Android Vulkan HAL** is selected independently by `MALI_ICD_LIB` when the
  process loads ZenFox `libvulkan.so.1`.
- **OpenCL** uses the guest's system ICD by default. The ZenFox 1.0 baseline is
  installed under `lib/zenfox-opencl` and loaded only with
  `PROOT_SPHAL_OPENCL=1`; otherwise ffmpeg and mpv resolve their required
  `OPENCL_1.2` symbols from the guest.
- **stock Termux:X11** receives those images through standard DRI3; there is no
  project-private client/server protocol to keep in sync.

The GIPA patch checks that the named function pointer and returned
`vkCreateInstance` pointer are executable, non-writable mappings from the same
non-deleted `/vendor` or `/odm` pathname. This catches ABI/layout mistakes; it
is not a security boundary against a compromised vendor process image.

ZenFox's dispatch state is process-global and documented upstream as one
instance and one device per process. Do not infer concurrent independent
instance support from successful serial create/destroy cycles.

The OpenCL library is a direct, provider-qualified OpenCL 1.0 core-compute
baseline, not a multi-vendor ICD loader. It intentionally fails before `main`
when the selected provider lacks a required baseline symbol.

Each row in the qualification matrix is a separate target process. Mixed
EGL/GLES/GL/GBM/OpenCL/Vulkan loading and cross-API object interoperability are
not qualified by successful standalone targets.

## Source ownership

All external revisions are pinned in `build/source-lock.json`. Reviewable
changes live under `patches/`. The build fetches clean upstream trees and fails
if a patch no longer applies. Proprietary Android libraries must never be
committed or redistributed.

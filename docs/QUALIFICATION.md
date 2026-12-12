# Qualification matrix

The qualification results below were produced with the previous source lock,
ZenFox revision `3e23b8cf8c97acb70cae2e5887f0a4995e628e12`. The current lock
moves to the uDroid Wayland-WSI head
`d5cdf22d3d8fe21841cfc2ac7c76007ddc601562`; that head requires requalification.
Only the EGL and Vulkan targets have been compiled so far.

That previous lock's clean Jammy-based `scripts/build.sh` run packaged its GL,
EGL, GLES, Vulkan, OpenCL, OpenVG, GBM, GLFW, GLU, and GLUT libraries plus 16
BCn shaders. That exact staged
runtime passed the requested GL 1.0–3.2 compatibility and GL 3.3–4.6 core
draw/readback matrix, GLES 1.1 through 3.2 pbuffer draw/readback, five
GBM/EGL and OpenCL cycles, 60 XCB Vulkan immediate presents, and 12 OpenVG
rendering/readback checks through uDroid Dev PRoot on Mali-G57 MC3. The
Vulkan probe loaded all 16 staged BCn shaders. These are smoke tests, not
API conformance or full-desktop qualification.

At 480×320 XCB immediate present, four-second Vulkan clear runs with the
viewer detached varied from 1,668–2,134 FPS in the native Bionic build and
1,595–1,909 FPS through PRoot. This short series is too variable to claim a
stable native-to-guest ratio or the 98% performance target.

The historical rows below refer to pinned ZenFox revision
`709d2e2d0b334aa4f97fb1a93b9d3fad30eaed89` plus the qualified local patches.
Rows distinguish earlier source-build evidence from the fresh packaged-device
checks. Do not promote the archive until the remaining gates pass.

A clean pinned-source `scripts/build.sh` run completed after the GLFW,
libhybris linker, and GL 3.1 version patches. The tested runtime was packaged
in the uDroid Dev APK.

| Target | Isolated evidence | Important limit |
| --- | --- | --- |
| Vulkan | Enumeration, visible XCB AHardwareBuffer/standard DRI3, fullscreen FIFO/immediate, resize, five serial cycles. With the embedded display active, the packaged XCB probe passed 300 frames in each of mailbox, immediate, and `VULKAN_NOVSYNC=1` modes. A source-built vkmark cube also painted in the embedded display | The XCB probe measured about 62, 83, and 83 present calls/sec at 480×320; fullscreen vkmark cube measured 61 FPS mailbox and 69 FPS immediate/forced no-vsync. These are different workloads, and neither proves GL/Vulkan conformance or display-frame delivery. Concurrent independent instances intermittently returned empty physical-device properties in an eight-thread lifecycle probe on both rootfs backends; ZenFox currently specifies one instance/device per process. An eight-thread Android `libvulkan` control passed 100 cycles per thread. |
| EGL / GLES / GLX | Packaged EGL/GLX rendering, plus `egl-gles-versions` requested ES 1.1, 2.0, 3.0, 3.1, and 3.2 contexts on an EGL pbuffer; each returned at least the requested version and the expected pixel on Mali-G57 MC3 | ES2 and ES3.0/3.1 requests returned ES3.2; the probe does not establish conformance. ES1 on a GBM window failed at `eglMakeCurrent`, while the EGL pbuffer and legacy X11 paths worked |
| GL 1.x–3.x compatibility | Visible GL1 gears and desktop-GL `glmark2`; `glx-compat-draw` requested GL 1.0–1.5 and drew/read back a green fixed-function triangle without a GL error, then requested GL 2.0, 2.1, 3.0, 3.1, and 3.2, compiled corresponding GLSL, and read back the expected green pixel on Mali-G57 MC3. GL 3.1 returns 3.1 / GLSL 1.40 instead of being rounded down to 3.0 | GL 1.0 returned the available 1.1 context. These narrow paths do not establish version conformance or validate every extension |
| GL 3.3–4.x core | `glx-core-draw` requested 3.3 and 4.0 through 4.6, compiled corresponding GLSL, and read back the expected green pixel on Mali-G57 MC3; the earlier 4.6 frame was visible in the embedded display | This checks one shader/draw/present path, not GL conformance; ZenFox emulates desktop GL over GLES and advertises some unimplemented extensions |
| GLES1 | Fixed-function context and visible changing frames; short GLES1/GLES2 regression after SONAME correction | Vendor ES1 support remains device-dependent |
| GLU / GLUT | Fresh packaged build rendered a fullscreen teapot in the screen capture | Depends on ZenFox GL/GLX implementation |
| GLFW | The packaged library passed five fullscreen create/swap/destroy cycles with 10 frames per cycle in both default GL and requested GL 3 contexts; the patched source-built library also passed five 180-frame cycles in each mode after staging the guest's missing `libxcb-xkb1`, `libxkbcommon0`, and `libxkbcommon-x11-0` libraries | The probe checks GL errors and XCB reconnect after each teardown, but visual output was not checked in this run. The fallback `SHIM_DMABUF=0` path stalled the embedded X server and remains unqualified |
| GBM | AHB symbol path plus repeated BO allocation/map/write/read/destroy and fd ownership probes; fresh packaged EGL-GBM render/swap/teardown probe passed five cycles | User-space AHB GBM only; no DRM/KMS claim |
| OpenCL | Exact shim/provider provenance and five pthread vector-compute lifecycle cycles | Direct OpenCL 1.0 baseline only; not an ICD or 1.1+ ABI |
| DRM / DRI | Not shipped | Draft fake-DRM work did not clear the safety review and is excluded |
| XFCE desktop | Fresh packaged launcher reached a visible panel, dock, and desktop icons on `:0`; standalone `xfwm4` survived; another three-minute session survived fullscreen GLU/GLFW windows | A separate run later aborted in libwnck's fallback-icon path; cause unproven. GLX visual mismatch disabled xfwm4 vsync, and this guest lacks its configured wallpaper |

An additional source-built KDE/Plasma X11 check reached an active Mali-G78
OpenGL compositor and a painted, decorated desktop after hiding
`GL_ARB_texture_storage` for KWin's GL 3.0 context. The GLX/AHardwareBuffer
bridge used for this check is not in the packaged archive; KDE is not yet a
packaged qualification result. See [KWin graphics contract](KWIN_GRAPHICS_CONTRACT.md).

The build additionally checks every staged ELF for AArch64 identity, its exact
SONAME, absence of absolute runtime paths and absence of Bionic
`libnativewindow.so`. It rejects fake `libdrm`, DRI/VA, old ICD/layer manifests,
and absolute symlinks. CI allowlists every regular file and symlink in the
private ZenFox directory; the build has no step that reads or copies a device
vendor partition.

Targets are qualified in separate processes. Mixed API loading and cross-API
object interoperability are outside the current evidence.

## Required gates

1. `vulkaninfo --summary`
2. `vulkan-thread-lifecycle 1 5`
3. `vulkan-xcb-present --frames 60`, with visible output; separately test `--present-mode mailbox` and `--present-mode immediate`
4. fullscreen FIFO `vkmark`
5. resize, surface loss, X disconnect, and clean teardown
6. five serial cold-start cycles
7. EGL, GLES1–3.2 and GLX probes; `glx-compat-draw` for GL 1.0–3.2, `glx-core-draw` for GL 3.3 and 4.0–4.6; packaged `egl-gles-versions`, `glu-glut-visible`, and `glfw-visible`
8. GBM BO probe and `gbm-egl-lifecycle` through `proot-sphal-run`
9. OpenCL 1.0 vector-compute lifecycle probe with exact library mappings
10. OpenVG rendering/readback with the staged library
11. compositor and desktop soak

Run the packaged OpenCL gate with the exact candidate path so its `dladdr`
provenance check cannot pass against a system or vendor loader:

```sh
OPENCL_SHIM_EXPECTED=/opt/proot-sphal-candidate/lib/zenfox/libOpenCL.so.1 \
  /opt/proot-sphal-candidate/bin/proot-sphal-run \
  /vendor/lib64/egl/libGLES_mali.so \
  /opt/proot-sphal-candidate/libexec/opencl-baseline
```

The concurrent form of `vulkan-thread-lifecycle` remains packaged as a
regression probe, but no concurrent result is claimed for this migration.
ZenFox uses singleton process-global instance/device dispatch, so concurrent
independent lifecycles are a known correctness risk until the loader is changed
and requalified. A passing libhybris TLS canary alone would not prove ZenFox
dispatch concurrency.

Immediate-mode `vkmark` is optional. It measures uncapped producer throughput,
not physical display FPS, and is not a replacement for the FIFO gate.

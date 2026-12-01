# Qualification matrix

All rows below refer to pinned ZenFox revision
`709d2e2d0b334aa4f97fb1a93b9d3fad30eaed89` plus the qualified local patches.
Rows distinguish earlier source-build evidence from the fresh packaged-device
checks. Do not promote the archive until the remaining gates pass.

| Target | Isolated evidence | Important limit |
| --- | --- | --- |
| Vulkan | Enumeration, visible XCB AHardwareBuffer/standard DRI3, fullscreen FIFO/immediate, resize, five serial cycles | Singleton process-global dispatch; concurrent independent lifecycles unqualified |
| EGL / GLES2 / GLX | EGL context, GLES rendering, GLX information and visible swapped rendering | One common GLES SPHAL root |
| GLES1 | Fixed-function context and visible changing frames; short GLES1/GLES2 regression after SONAME correction | Vendor ES1 support remains device-dependent |
| GLU / GLUT | Fresh packaged build rendered a fullscreen teapot in the screen capture | Depends on ZenFox GL/GLX implementation |
| GLFW | Fresh packaged build cleared a fullscreen window for five lifecycle cycles; one earlier run aborted after its first cycle | Intermittent lifecycle failure remains under investigation; mixed-platform and stale `EGLDisplay` use unqualified |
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
3. `vulkan-xcb-present --frames 60`, with visible output
4. fullscreen FIFO `vkmark`
5. resize, surface loss, X disconnect, and clean teardown
6. five serial cold-start cycles
7. EGL, GLES1/2 and GLX probes; packaged `glu-glut-visible` and `glfw-visible`
8. GBM BO probe and `gbm-egl-lifecycle` through `proot-sphal-run`
9. OpenCL 1.0 vector-compute lifecycle probe with exact library mappings
10. compositor and desktop soak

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

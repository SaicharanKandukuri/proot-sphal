# KWin graphics contract

For a new Termux/Ubuntu setup, follow the [KDE X11 build and launch guide](KDE_X11.md).

## Glamor checkpoint (2026-12-03)

With the experimental `-glamor` X server, the guest EGL shim must use
`SHIM_AHB_SOCKET=1`. Glamor rejects its raw-FD DRI3 fallback; the socket
transport imported AHardwareBuffers successfully after rebuilding EGL with
`patches/mali-kwin/0001-use-ahb-socket-for-glamor-dri3.patch`.
`glxinfo -B` reported Mali-G57 MC3, and KWin reported active OpenGL compositing
on that renderer. An X11 root capture after a window move contained the Plasma
wallpaper, panel, decorations, and text. A resized and moved xterm also painted
in the X11 root capture. After 60 alternating move/resize cycles, another X11
capture still showed the complete desktop and KWin still reported Mali OpenGL
compositing. Android-view presentation and long-duration stability remain
unverified; the viewer was behind the lock screen.

## Working-session checkpoint (2026-12-01)

This is a source and runtime checkpoint, not a release qualification. The
visible Mali-G78 session used:

- [ZenFox fork](https://github.com/SaicharanKandukuri/Mali_Termux-WSI/tree/feat/proot-kwin-texture-from-pixmap)
  at `ed335b6`, based on ZenFox3 `709d2e2`. For a guest build, use this
  revision with the compiler flags and dependencies in the
  [device build instructions](../README.md#ubuntu-build-configure-and-run),
  but skip their upstream patch loop; these changes are already in this fork.
- [Termux:X11 fork](https://github.com/RandomCoderOrg/termux-x11/tree/feat/kwin-ahb-current)
  at `fbffcd3`, based on upstream
  `24ce207`; `:0` ran its standalone debug APK. The installed APK and the
  local build both had SHA-256
  `62378b0c062f3ecf63767b075e50772f1c5d1e82aff1cc67b39bc090c61cf344`.
- Ubuntu aarch64 PRoot with KWin X11 `6.6.4`, Plasma Workspace `6.6.7`,
  and `proot-sphal-run` from this branch. The X11 viewer must be attached.
- KWin loaded the preserved pre-application-fix `libGL.so.1`, SHA-256
  `96c22b695297b40ada406e62069bb8a06adc677881f3f02c49c748b339a3f385`.
  Newly launched Alacritty and System Settings used the later GL build,
  SHA-256 `f7657c4a2e234ffdf042de86688431e45f765bc22dfb569a188dede1b54be424`.
  The fallback `libEGL.so.1` had SHA-256
  `e92683ee9902072775619cbb72a00c10a5fea966281ac2872dcafd8794037849`.

The GL search path for KWin put the preserved GL directory first, then the
newer GL directory, then the EGL fallback. Application launches omitted the
preserved directory. In both cases `DISPLAY=:0`, `GLX_LORIE_AHB=1`, and
`SHIM_PRESENT_COPY=1` were set; `proot-sphal-run` defaulted
`GLX_HIDE_EXT=GL_ARB_texture_storage`. Launch KWin inside the active Plasma
DBus session with `XDG_SESSION_TYPE=x11`, `XDG_CURRENT_DESKTOP=KDE`, and its
existing `XDG_RUNTIME_DIR`/`DBUS_SESSION_BUS_ADDRESS`:

```sh
LD_LIBRARY_PATH="$HOME/kwin-glibc-test-20261130/build-kwin-prior:$HOME/kwin-glibc-test-20261130/build-no-refresh:$HOME/kwin-glibc-test-20261130/build-final-candidate:$HOME/kwin-glibc-test-20261130/build" \
  GLX_LORIE_AHB=1 SHIM_PRESENT_COPY=1 \
  /opt/proot-sphal/bin/proot-sphal-run /vendor/lib64/egl/libGLES_mali.so \
  kwin_x11 --replace
```

For new applications, omit `build-kwin-prior` from `LD_LIBRARY_PATH` and use
the same launcher and graphics flags. Check `/proc/<pid>/maps` for the actual
GL/EGL objects; the first `LD_LIBRARY_PATH` entry alone is not proof of what
was loaded. The session showed decorated Plasma windows, working compositing
and wobbly effects; newly launched Alacritty and Settings painted. At this
earlier checkpoint, window movement remained visibly slow. A single rebuilt
GL library has **not** been shown to replace both live binaries, and the
preserved KWin binary's exact
source revision was not recovered. Keep those hashes until a source-built
single-library replacement passes the same device checks.

The later blank System Settings regression was a launch-environment mix-up,
not a Plasma package change. It loaded the preserved KWin `libGL.so.1` and
repeatedly reported `Framebuffer incomplete: 0x8cd6`. Relaunching only
System Settings with the newer `libGL.so.1` rendered its full UI and emitted
no framebuffer errors. The live session now gives the old GL directory only
to KWin; Plasma and applications use the newer one. Breeze Dark had been
saved in the guest's original `/tmp/kwin-fixed-config`, while a later
`--shared-tmp` session read a different, Breeze Light config at the same
path. The dark config was preserved under `/root/.config/udroid-kde-dark` and
selected as `XDG_CONFIG_HOME` for the restored session.

The table below records the initial audit of KWin X11 6.6.4 against the
pinned ZenFox source and a locally patched Termux:X11 build. Its observations
precede the GLX/AHardwareBuffer bridge tests.

## Current device result

The KWin X11 6.6.4 patch in `patches/kwin-x11/` clears the GLX texture dirty
flag after a strict rebind. With `GLStrictBinding=true`, a 600-move/9.6-second
direct X11 window-move probe on Mali-G78 produced about 28–32 compositor
swaps/s with packaged KWin and about 52–60 swaps/s with the patched build in
warmed runs. EGLImage imports fell from roughly eight per frame to one
changing pixmap. Live xterm typing repainted with the patch.

A corrected 300-event title-bar probe first raised xterm and required its X
coordinate to change by exactly 50 pixels. With persistent VBOs enabled, the
default 20×20 wobbly mesh reached about 43–60 swaps/s across verified runs;
disabling the effect reached about 55–58 swaps/s, and a 10×10 mesh with the
same physics reached about 50–60 swaps/s. Earlier drag comparisons targeted
System Settings after xterm fell behind it and are invalid. Disabling
persistent VBOs reduced a verified default-mesh drag to about 35–42 swaps/s.
These probes do not establish stable 60 FPS or justify changing the effect's
default appearance. The effect and VBO settings were restored afterward.

The second KWin patch adds an opt-in `KWIN_X11_FULL_DAMAGE=1` path. Apply both
patches to KWin X11 6.6.4 and set that variable when launching the patched
`kwin_x11`. The default still fetches precise X damage regions. On the same
binary with the flag off, a verified 300-event xterm drag missed 143 of 198
target frames; the moving xterm's XFixes reply took a median 12.1 ms. With the
flag on, the reply wait disappeared and matched drags missed 4 of 310, 40 of
256, and 2 of 304 target frames across three runs. The last run's compositor
finished before its target on all but a few frames; the remaining misses were
mostly late synthetic-vblank callbacks. The user also reported that manual
dragging no longer felt stuttery. A changing-text xterm visibly painted
through line 40. This is a strong latency result for this session, not a
long-duration or cross-device qualification; full-buffer repainting can cost
more than precise-region fetching for small damaged areas. The optional path
uses [XDamage 1.1's](https://sources.debian.org/src/xorgproto/2018.4-4/damageproto.txt)
specified `DamageSubtract(repair=None, parts=None)` behavior.
The clean two-change KWin build, without timing instrumentation, was then
launched with the flag; a 300-event drag moved xterm by 50 pixels, the
compositor stayed active, and the terminal and Plasma windows painted in the
Android view.

The cache-free GLX/AHardwareBuffer bridge now runs KWin's OpenGL compositor
with Plasma, a decorated xterm, and an interactive launcher. A focused probe
passes full and partial pixmap updates, orientation, rebind, and the GLX
requirement that the texture image is null after `glXReleaseTexImageEXT`.
The bridge creates a fresh EGLImage for each bind; retaining one across
release was not qualified for desktop use and is not enabled.

With the Android viewer attached, 600 paced X window moves in 9.6 seconds
advanced its SurfaceFlinger layer by 567 frames. A separate 15-second screen
recording showed the moving window and no black frames in the sampled desktop
region. This establishes a working accelerated path for that workload, not
general 60 FPS or a completed long-duration stability test. Isolated black
`screencap` stills did not recur in that recording, so their cause remains
unresolved; they are not evidence for an EGL or GLX source regression.

The current worktree's freshly built EGL and GLX shims also passed a separate
15-second Android recording with 550 captured frames and no black frames in
the sampled desktop region. During that recording, 600 paced X window moves
completed in 9.6 seconds with no X errors. KWin's support report confirmed
active OpenGL compositing through GLX on Mali-G78, and live typing repainted
the decorated xterm. This qualifies the rebuilt pair for these workloads;
it does not establish sustained frame pacing or general application stability.
The X server's offscreen AHardwareBuffer unlock change and the GLX bridge
remain local patches, not part of a published package. One xterm resize
painted correctly; multi-context texture ownership, repeated resize and
teardown, and sustained mixed-app testing remain open.

## Accelerated desktop check

On Mali-G78, a fresh `:0` session with the local GLX/AHardwareBuffer bridge
showed an active KWin OpenGL compositor, a painted Plasma desktop and panel,
and a decorated xterm with visible title text and buttons. The panel launcher
mapped its X window in 99 ms after its initial load, but the Android view
showed it seconds later. Presentation latency remains unresolved.

KWin allocates an immutable `GL_RGBA8` decoration texture and uploads BGRA
pixels with `GL_UNSIGNED_INT_8_8_8_8_REV`. The bridge translated the type to
`GL_UNSIGNED_BYTE`, but GLES rejected the upload with `GL_INVALID_OPERATION`;
both the 30-pixel titlebar and larger decoration assets were affected. A
standalone probe reproduced the failure and showed that mutable `glTexImage2D`
plus the same BGRA upload succeeds. With `GL_ARB_texture_storage` hidden in
KWin's GL 3.0 context, KWin selected the mutable path, the upload errors
stopped, and the clean-session screenshot showed the decorations. The PRoot
launcher now hides that extension by default unless the caller sets
`GLX_HIDE_EXT`. This is a conservative compatibility rule, not a claim that
immutable BGRA uploads or core GL 4.2+ texture storage are fixed.

The old Android view held a stale frame across repeated KWin replacements;
restarting Termux:X11 and its Android activity was required for a valid visual
check. The local bridge and X11 changes are not yet part of the packaged
PRoot archive, and desktop soak/resize/damage tests remain open.

## Initial X11 audit (historical)

`KWin X11 → GLX → ZenFox GL/EGL shim → Termux:X11 pixmaps → Android display`

| Requirement | KWin use | Current observation | Gate |
| --- | --- | --- | --- |
| Desktop GL context and shaders | Creates a shared GLX context and checks GLSL, NPOT textures, FBOs, and a complex shader | Context creation succeeds; legacy shader aliases and derivatives need separate checks | Compile and draw the KWin startup shader without errors |
| `GLX_EXT_texture_from_pixmap` | Requires FBConfigs that bind RGB/RGBA X pixmaps, then creates a GLXPixmap and binds it as a texture | ZenFox does not advertise the extension, returns unsupported for the texture FBConfig attributes, and lacks `glXBindTexImageEXT` / `glXReleaseTexImageEXT` | A standalone XComposite pixmap renders correctly as a GL texture, including alpha and Y orientation |
| Updated window contents | Releases/rebinds the pixmap on damage when strict binding is enabled | A second paint into one redirected window stayed stale when the old EGLImage was reused. A fresh EGLImage from the same AHB handle sampled the repaint both with a new GL texture and with the original texture ID. | Repaint, move, resize, and destroy windows repeatedly through the GLX API without stale or damaged pixels |
| Pixmap transport | Direct import needs an exported FD, matching format/modifier, and synchronization | The patched X server exported a 64×64 XComposite-redirected window as an AHB. A PRoot receiver imported it with ARM EGL/Mali-G78 and sampled both the initial paint and a repaint. The server may first pixman-copy a regular pixmap into AHB; this does not establish zero-copy. | Test alpha, resize, teardown, and synchronization under sustained window updates |
| Guest AHardwareBuffer receive | A private X11 handle path needs Android receive and EGL native-buffer entry points inside glibc | Both a 3×2 native-to-PRoot RGBA8 round trip and the redirected X11 window import passed as `GL_TEXTURE_2D`. The XRGB window needed R/B swizzle; readback matched its two painted colors within one UNORM value. Guest CPU AHB lock returned `-38`, while GPU import succeeded. | Integrate the proven import into GLX and check 24/32-bit visuals, alpha, resize, and lifetime |
| ARGB window alpha | KWin binds 32-bit window pixmaps as RGBA textures | The local Termux:X11 patch now chooses AHB format 5 for depth-32 pixmaps. On Mali-G78, a redirected 32-bit window's first pixel was `10 20 40 80`; PRoot/Mali sampled `40 20 10 80` and then `a0 b0 c0 40` after repaint. The 24-bit XRGB test still passes. | Verify this through GLX, including mixed 24/32-bit windows and teardown |
| Output presentation | GLX swap and X11-to-Android renderer | A plain uncomposited X11 window reaches Android, whereas KWin-composited output is black | KWin test window visible on Android, then full Plasma with panel and applications |

The existing ZenFox GLX pixmap code copies **GL render target → X pixmap**.
KWin needs **X pixmap → GL texture**. The former cannot satisfy the latter.
Do not set the missing FBConfig attributes to true or advertise the extension
until the independent pixel, damage, and lifetime gates pass.

The verified guest `libGL.so` (SHA-256
`2c7fea902c86effe272db5aaab339cdc527016fdfc68cc13a22fbc951542ae7c`)
does not export `glXBindTexImageEXT` or `glXReleaseTexImageEXT`. Its
`glXQueryExtensionsString` omits `GLX_EXT_texture_from_pixmap`, and its FBConfig
attribute switch does not handle the bind-to-texture attributes. KWin 6.6.4
queries those attributes and calls both functions when composing X11 surfaces.
The successful redirected-window round trip verifies the transport and one
repaint case; it does not make this GLX contract available.
KWin refreshes a damaged pixmap through release/bind only with strict binding
enabled; the initial compositor test must enable that setting or prove a
different update mechanism. A fresh EGLImage works with KWin's existing GL
texture ID, so the bridge must not delete the application's texture.

Termux:X11 PR #1095 adds `fds_from_pixmap` and a private request returning
the full AHardwareBuffer. The patch was locally integrated with current
Termux:X11, built, installed, and microprobed on the device; it is not yet
an upstream release. Its export first converts a regular pixmap to an
AHardwareBuffer using pixman, so exportability does not imply a zero-copy
producer. Its FD path reports `DRM_FORMAT_MOD_LINEAR`; the real layout and
importability must be confirmed on the target driver before using that FD as
a texture. The private AHardwareBuffer path may retain layout information,
but requires an explicit guest-side receive/import contract. ZenFox already
has an `EGL_NATIVE_BUFFER_ANDROID` → `glEGLImageTargetTexture2DOES` import
sequence in its GL external-memory code; it does not yet receive the private
X11 request or expose KWin's GLX texture-from-pixmap API. The installed
test build establishes transport only; it is not a working KWin fix.

The symbol probe deliberately leaves the Android libraries loaded for its
short process lifetime: explicit `hybris_dlclose` aborted while unregistering
TLS in this runtime. This is not a reason to leave per-pixmap resources live;
their buffers, images, FDs, and GL textures still need explicit release.

KWin's optional swap-control, buffer-age, and partial-swap extensions are
performance/latency work, not the first black-desktop blocker.

## Alternative paths

KWin's EGL-on-X11 backend also imports native X pixmaps as EGLImages and
requires `EGL_KHR_image` (or image-base plus image-pixmap) and
`GL_OES_EGL_image`. The current ZenFox `EGL_NATIVE_PIXMAP_KHR` branch expects
a GBM/native buffer, not KWin's X pixmap ID. Forcing EGL alone therefore does
not establish a working import path.

DroidDeck's accelerated desktop uses a different boundary:
`KWin Wayland → Mesa/Zink → Wayland dma-buf → Android-side Wayland/Vulkan compositor`.
Its KWin patch selects a nested render node, and the Android compositor
advertises dma-buf formats/modifiers and imports submitted buffers. This
avoids GLX texture-from-X-pixmap, but depends on a complete Wayland/GBM/DRM
and dma-buf contract. Its host logs distinguish dma-bufs copied into its
screen swapchain from AHardwareBuffers eligible for a direct display layer;
Wayland/dma-buf does not by itself imply zero-copy. Its code is a reference
for those contracts, not a drop-in fix for this X11 stack.

The pinned ZenFox source contains a Wayland EGL/dma-buf transport and an AHB
GBM implementation, but this PRoot package deliberately does not ship its
fake `libdrm.so.2`. `gbm_bo_import` is also unimplemented. Before considering
the DroidDeck route here, probe whether KWin can open a valid render node,
allocate and import the required GBM buffers, and negotiate actual dma-buf
formats/modifiers with an Android-side Wayland host. A Wayland symbol list is
not proof of those contracts.

## Validation order

1. Freeze source revisions and inventory all KWin GLX/EGL entry points,
   queried extensions, FBConfig/EGL attributes, and required shader features.
2. Transfer a known asymmetric AHardwareBuffer from a native sender to a
   glibc guest. Import and sample it through an FBO. Check stride, format,
   alpha, Y orientation, producer completion, both 2D and external texture
   targets, repeated writes, and both destruction orders. KWin needs an
   ordinary 2D or rectangle texture; external-only sampling is insufficient.
3. Probe the selected X11 path without Plasma: private request on a simple
   pixmap, then XComposite redirected pixmaps from software- and GPU-drawn
   windows. Check update freshness, damage, resize, fences, and release.
4. Test the GLX texture-from-pixmap contract independently: extension string,
   RGB/RGBA FBConfigs, 24/32-bit visuals, drawable attributes,
   bind/release/rebind, and teardown. Do not advertise it before these pass.
5. Implement only a path whose probe passes. Keep direct import distinct from
   any CPU-upload fallback; report which path each window actually uses.
6. Run KWin with one plain window, then Plasma with panel and applications.
   Check Android output as well as X11 captures, drag/resize, repeated repaint,
   and sustained frame timing. A successful context or shader compile alone
   is insufficient.

## Sources

- [KWin X11 6.6.4 GLX backend](https://github.com/KDE/kwin-x11/blob/v6.6.4/src/backends/x11/standalone/x11_standalone_glx_backend.cpp)
- [KWin X11 6.6.4 EGL backend](https://github.com/KDE/kwin-x11/blob/v6.6.4/src/backends/x11/standalone/x11_standalone_egl_backend.cpp)
- [GLX_EXT_texture_from_pixmap specification](https://registry.khronos.org/OpenGL/extensions/EXT/GLX_EXT_texture_from_pixmap.txt)
- [Installed Termux:X11 DRI3 hooks](https://github.com/termux/termux-x11/blob/c5d0920/lorie/src/main/cpp/lorie/InitOutput.c)
- [Termux:X11 pixmap-FD export proposal](https://github.com/termux/termux-x11/pull/1095)
- [DroidDeck desktop launch](https://github.com/Droid-Deck/DroidDeck/blob/df2cfa40b3997cc90f93fb6d6311955d909b6ea2/tools/linuxfs/desktop/droiddeck-desktop)
- [DroidDeck nested render-node patch](https://github.com/Droid-Deck/DroidDeck/blob/df2cfa40b3997cc90f93fb6d6311955d909b6ea2/tools/ubuntu/patches/kwin/0002-select-explicit-nested-render-node.patch)
- [DroidDeck Wayland dma-buf host](https://github.com/Droid-Deck/DroidDeck/blob/df2cfa40b3997cc90f93fb6d6311955d909b6ea2/app/src/main/cpp/waylandcomp/src/wl_dmabuf.c)
- [DroidDeck buffer import and presentation diagnostics](https://github.com/Droid-Deck/DroidDeck/blob/df2cfa40b3997cc90f93fb6d6311955d909b6ea2/app/src/main/cpp/waylandcomp/src/compositor.c)

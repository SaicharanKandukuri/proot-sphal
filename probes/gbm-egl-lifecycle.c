#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <gbm.h>

#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef EGL_PLATFORM_GBM_KHR
#define EGL_PLATFORM_GBM_KHR 0x31D7
#endif

static int origin(const char *name, const void *symbol)
{
    Dl_info info;
    if (!dladdr(symbol, &info) || !strstr(info.dli_fname, "/lib/zenfox/")) {
        fprintf(stderr, "%s did not resolve to ZenFox\n", name);
        return 0;
    }
    printf("%s: %s\n", name, info.dli_fname);
    return 1;
}

static int cycle(void)
{
    int fd = open("/dev/null", O_RDONLY);
    struct gbm_device *dev = NULL;
    struct gbm_surface *surface = NULL;
    struct gbm_bo *bo = NULL;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface window = EGL_NO_SURFACE;
    EGLConfig config = NULL;
    EGLint count = 0;
    int ok = 0;
    const EGLint attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_NONE
    };
    const EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };

    if (fd < 0 || !(dev = gbm_create_device(fd)) ||
        !(surface = gbm_surface_create(dev, 64, 64, GBM_FORMAT_ARGB8888,
                                       GBM_BO_USE_RENDERING | GBM_BO_USE_SCANOUT)))
        goto out;
    display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, dev, NULL);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL) ||
        !eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(display, attrs, &config, 1, &count) || count < 1)
        goto out;
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx_attrs);
    window = eglCreateWindowSurface(display, config, (EGLNativeWindowType)surface, NULL);
    if (context == EGL_NO_CONTEXT || window == EGL_NO_SURFACE ||
        !eglMakeCurrent(display, window, window, context))
        goto out;
    glClearColor(0.2f, 0.4f, 0.6f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (glGetError() != GL_NO_ERROR || !eglSwapBuffers(display, window) ||
        !(bo = gbm_surface_lock_front_buffer(surface)))
        goto out;
    ok = 1;
out:
    if (!ok)
        fprintf(stderr, "GBM/EGL cycle failed: EGL=0x%x GL=0x%x\n",
                eglGetError(), glGetError());
    if (bo) gbm_surface_release_buffer(surface, bo);
    if (display != EGL_NO_DISPLAY) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (window != EGL_NO_SURFACE) eglDestroySurface(display, window);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        eglTerminate(display);
    }
    if (surface) gbm_surface_destroy(surface);
    if (dev) gbm_device_destroy(dev);
    if (fd >= 0) close(fd);
    return ok;
}

int main(void)
{
    if (!origin("GBM", (const void *)gbm_create_device) ||
        !origin("EGL", (const void *)eglGetPlatformDisplay) ||
        !origin("GLES", (const void *)glClear))
        return 1;
    for (int i = 0; i < 5; ++i) {
        if (!cycle()) return 1;
        printf("GBM/EGL cycle %d/5 passed\n", i + 1);
    }
    return 0;
}

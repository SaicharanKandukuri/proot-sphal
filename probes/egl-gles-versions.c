#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif
#ifndef EGL_OPENGL_ES3_BIT_KHR
#define EGL_OPENGL_ES3_BIT_KHR 0x0040
#endif
#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

static int check_version(int major, int minor)
{
    printf("BEGIN ES %d.%d\n", major, minor);
    fflush(stdout);
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface pbuffer = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    EGLConfig config = NULL;
    EGLint count = 0;
    int ok = 0;
    const EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, major == 1 ? EGL_OPENGL_ES_BIT :
                             major == 2 ? EGL_OPENGL_ES2_BIT : EGL_OPENGL_ES3_BIT_KHR,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_NONE
    };
    const EGLint context_attrs[] = {
        EGL_CONTEXT_CLIENT_VERSION, major,
        EGL_CONTEXT_MINOR_VERSION_KHR, minor,
        EGL_NONE
    };
    const EGLint pbuffer_attrs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};

    display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL))
        goto out;
    if (!eglBindAPI(EGL_OPENGL_ES_API))
        goto out;
    if (!eglChooseConfig(display, config_attrs, &config, 1, &count) || count != 1)
        goto out;
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attrs);
    pbuffer = eglCreatePbufferSurface(display, config, pbuffer_attrs);
    if (context == EGL_NO_CONTEXT || pbuffer == EGL_NO_SURFACE ||
        !eglMakeCurrent(display, pbuffer, pbuffer, context))
        goto out;

    const char *version = (const char *)glGetString(GL_VERSION);
    int actual_major = 0, actual_minor = 0;
    if (!version ||
        (sscanf(version, "OpenGL ES %d.%d", &actual_major, &actual_minor) != 2 &&
         sscanf(version, "OpenGL ES-CM %d.%d", &actual_major, &actual_minor) != 2 &&
         sscanf(version, "OpenGL ES-CL %d.%d", &actual_major, &actual_minor) != 2) ||
        actual_major < major || (actual_major == major && actual_minor < minor)) {
        fprintf(stderr, "FAIL ES %d.%d returned version=%s\n", major, minor,
                version ? version : "(null)");
        goto out;
    }
    glViewport(0, 0, 16, 16);
    glClearColor(0.f, 1.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    unsigned char pixel[4] = {0};
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    GLenum gl_error = glGetError();
    if (!version || gl_error != GL_NO_ERROR || pixel[0] != 0 ||
        pixel[1] != 255 || pixel[2] != 0 || pixel[3] != 255) {
        fprintf(stderr, "FAIL ES %d.%d version=%s pixel=%u,%u,%u,%u GL=0x%x EGL=0x%x\n",
                major, minor, version ? version : "(null)", pixel[0], pixel[1],
                pixel[2], pixel[3], gl_error, eglGetError());
        goto out;
    }
    printf("PASS ES %d.%d version=%s pixel=%u,%u,%u,%u\n", major, minor,
           version, pixel[0], pixel[1], pixel[2], pixel[3]);
    ok = 1;
out:
    if (!ok)
        fprintf(stderr, "ES %d.%d context/render failed: EGL=0x%x\n",
                major, minor, eglGetError());
    if (display != EGL_NO_DISPLAY) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (pbuffer != EGL_NO_SURFACE) eglDestroySurface(display, pbuffer);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        eglTerminate(display);
    }
    return ok;
}

int main(void)
{
    Dl_info info;
    if (!dladdr((const void *)eglGetPlatformDisplay, &info) ||
        !strstr(info.dli_fname, "/lib/zenfox/")) {
        fputs("EGL did not resolve to ZenFox\n", stderr);
        return 1;
    }
    const int versions[][2] = {{1, 1}, {2, 0}, {3, 0}, {3, 1}, {3, 2}};
    for (unsigned i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i)
        if (!check_version(versions[i][0], versions[i][1])) return 1;
    return 0;
}

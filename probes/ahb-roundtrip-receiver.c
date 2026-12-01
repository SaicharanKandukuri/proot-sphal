#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define WIDTH 3u
#define HEIGHT 2u
#define SOCKET_PATH "/data/data/com.termux/files/usr/tmp/ahb-roundtrip.sock"
#define EGL_NATIVE_BUFFER_ANDROID 0x3140
#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif
#define AHB_FORMAT_R8G8B8A8_UNORM 1u
#define AHB_USAGE_GPU_SAMPLED_IMAGE (1ULL << 8)
#define AHB_USAGE_CPU_WRITE_OFTEN (3ULL << 4)

typedef struct AHardwareBuffer AHardwareBuffer;
typedef struct {
    uint32_t width, height, layers, format;
    uint64_t usage;
    uint32_t stride, rfu0;
    uint64_t rfu1;
} AHardwareBuffer_Desc;

extern void *hybris_dlopen(const char *filename, int flag);
extern void *hybris_dlsym(void *handle, const char *symbol);
extern char *hybris_dlerror(void);

static const uint8_t pattern[HEIGHT][WIDTH][4] = {
    {{17, 34, 51, 255}, {68, 85, 102, 255}, {119, 136, 153, 255}},
    {{170, 187, 204, 255}, {221, 238, 15, 255}, {32, 49, 66, 255}},
};
static int peer = -1;

static const char *loader_error(void)
{
    const char *error = hybris_dlerror();
    return error != NULL ? error : "no loader detail";
}

static int fail(const char *stage, const char *format, ...)
{
    va_list arguments;
    fprintf(stderr, "RESULT=FAIL stage=%s detail=", stage);
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fputc('\n', stderr);
    if (peer >= 0) {
        ssize_t ignored = write(peer, "F", 1);
        (void)ignored;
    }
    return 1;
}

static int has_extension(const char *extensions, const char *wanted)
{
    const size_t length = strlen(wanted);
    const char *at = extensions;
    if (extensions == NULL)
        return 0;
    while ((at = strstr(at, wanted)) != NULL) {
        if ((at == extensions || at[-1] == ' ') &&
            (at[length] == '\0' || at[length] == ' '))
            return 1;
        at += length;
    }
    return 0;
}

static GLuint compile_shader(GLenum type, const char *source, const char **stage)
{
    GLuint shader = glCreateShader(type);
    GLint compiled = GL_FALSE;
    if (shader == 0) {
        *stage = type == GL_VERTEX_SHADER ? "vertex_shader_create" :
                                           "fragment_shader_create";
        return 0;
    }
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        char log[512] = {0};
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "SHADER_LOG type=0x%x %s\n", type, log);
        *stage = type == GL_VERTEX_SHADER ? "vertex_shader_compile" :
                                           "fragment_shader_compile";
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static int sample_image(GLenum target, EGLImageKHR image, uint8_t *pixels,
                        const char **stage, char *detail, size_t detail_size)
{
    static const char vertex_source[] =
        "attribute vec2 position; varying vec2 uv;"
        "void main(){gl_Position=vec4(position,0.0,1.0);"
        "uv=position*0.5+0.5;}";
    static const char fragment_2d[] =
        "precision highp float; varying vec2 uv; uniform sampler2D image;"
        "void main(){gl_FragColor=texture2D(image,uv);}";
    static const char fragment_external[] =
        "#extension GL_OES_EGL_image_external : require\n"
        "precision highp float; varying vec2 uv; uniform samplerExternalOES image;"
        "void main(){gl_FragColor=texture2D(image,uv);}";
    static const GLfloat vertices[] = {
        -1, -1, 1, -1, -1, 1, 1, 1,
    };
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bind_image =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)
            eglGetProcAddress("glEGLImageTargetTexture2DOES");
    GLuint vertex = 0, fragment = 0, program = 0, texture = 0;
    GLint linked = GL_FALSE, sampler;
    GLenum error;
    int ok = 0;

    if (bind_image == NULL) {
        *stage = "image_target_symbol";
        snprintf(detail, detail_size, "glEGLImageTargetTexture2DOES missing");
        goto out;
    }
    vertex = compile_shader(GL_VERTEX_SHADER, vertex_source, stage);
    if (vertex == 0) {
        snprintf(detail, detail_size, "vertex shader failed");
        goto out;
    }
    fragment = compile_shader(GL_FRAGMENT_SHADER,
                              target == GL_TEXTURE_2D ? fragment_2d :
                                                        fragment_external,
                              stage);
    if (fragment == 0) {
        snprintf(detail, detail_size, "fragment shader failed");
        goto out;
    }
    program = glCreateProgram();
    if (program == 0) {
        *stage = "program_create";
        snprintf(detail, detail_size, "glCreateProgram returned 0");
        goto out;
    }
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "position");
    glLinkProgram(program);
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        char log[512] = {0};
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        *stage = "program_link";
        snprintf(detail, detail_size, "%s", log);
        goto out;
    }

    while (glGetError() != GL_NO_ERROR) {}
    glGenTextures(1, &texture);
    glBindTexture(target, texture);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    bind_image(target, (GLeglImageOES)image);
    error = glGetError();
    if (error != GL_NO_ERROR) {
        *stage = "image_target_bind";
        snprintf(detail, detail_size, "target=0x%x gl_error=0x%x", target,
                 error);
        goto out;
    }
    glDisable(GL_BLEND);
    glDisable(GL_DITHER);
    glViewport(0, 0, WIDTH, HEIGHT);
    glUseProgram(program);
    sampler = glGetUniformLocation(program, "image");
    if (sampler < 0) {
        *stage = "sampler_uniform";
        snprintf(detail, detail_size, "uniform image not active");
        goto out;
    }
    glUniform1i(sampler, 0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, vertices);
    glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    error = glGetError();
    if (error != GL_NO_ERROR) {
        *stage = "draw";
        snprintf(detail, detail_size, "gl_error=0x%x", error);
        goto out;
    }
    glFinish();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    error = glGetError();
    if (error != GL_NO_ERROR) {
        *stage = "read_pixels";
        snprintf(detail, detail_size, "gl_error=0x%x", error);
        goto out;
    }
    for (uint32_t y = 0; y < HEIGHT; ++y) {
        for (uint32_t x = 0; x < WIDTH; ++x) {
            const uint8_t *actual = pixels + (y * WIDTH + x) * 4;
            if (memcmp(actual, pattern[y][x], 4) != 0) {
                *stage = "pixel_compare";
                snprintf(detail, detail_size,
                         "target=0x%x x=%u y=%u expected=%u,%u,%u,%u actual=%u,%u,%u,%u",
                         target, x, y, pattern[y][x][0], pattern[y][x][1],
                         pattern[y][x][2], pattern[y][x][3], actual[0],
                         actual[1], actual[2], actual[3]);
                goto out;
            }
        }
    }
    ok = 1;

out:
    if (texture != 0)
        glDeleteTextures(1, &texture);
    if (program != 0)
        glDeleteProgram(program);
    if (fragment != 0)
        glDeleteShader(fragment);
    if (vertex != 0)
        glDeleteShader(vertex);
    return ok ? 0 : -1;
}

int main(int argc, char **argv)
{
    const char *path = argc == 2 ? argv[1] : SOCKET_PATH;
    const uint64_t required_usage = AHB_USAGE_CPU_WRITE_OFTEN |
                                    AHB_USAGE_GPU_SAMPLED_IMAGE;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    AHardwareBuffer *buffer = NULL;
    AHardwareBuffer_Desc desc;
    void *nativewindow, *android_egl;
    int (*recv_handle)(int, AHardwareBuffer **);
    void (*describe)(const AHardwareBuffer *, AHardwareBuffer_Desc *);
    void (*release)(AHardwareBuffer *);
    EGLClientBuffer (*get_native_buffer)(const AHardwareBuffer *);
    PFNEGLCREATEIMAGEKHRPROC create_image = NULL;
    PFNEGLDESTROYIMAGEKHRPROC destroy_image = NULL;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLImageKHR image = EGL_NO_IMAGE_KHR;
    EGLConfig config;
    const char *egl_extensions, *gl_extensions, *stage = NULL;
    EGLint count = 0, major = 0, minor = 0;
    int listener = -1, result = 1;
    char detail[512];
    uint8_t pixels[WIDTH * HEIGHT * 4];
    static const EGLint config_attributes[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE,
    };
    static const EGLint surface_attributes[] = {
        EGL_WIDTH, WIDTH, EGL_HEIGHT, HEIGHT, EGL_NONE,
    };
    static const EGLint context_attributes[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE,
    };
    static const EGLint image_attributes[] = {EGL_NONE};

    if (argc > 2)
        return fail("arguments", "expected zero or one socket path");
    if (strlen(path) >= sizeof(address.sun_path))
        return fail("socket_path", "path is too long");

    nativewindow = hybris_dlopen("/system/lib64/libnativewindow.so",
                                 RTLD_NOW | RTLD_LOCAL);
    if (nativewindow == NULL)
        return fail("nativewindow_open", "%s", loader_error());
    recv_handle = (int (*)(int, AHardwareBuffer **))hybris_dlsym(
        nativewindow, "AHardwareBuffer_recvHandleFromUnixSocket");
    describe = (void (*)(const AHardwareBuffer *, AHardwareBuffer_Desc *))
        hybris_dlsym(nativewindow, "AHardwareBuffer_describe");
    release = (void (*)(AHardwareBuffer *))hybris_dlsym(
        nativewindow, "AHardwareBuffer_release");
    if (recv_handle == NULL || describe == NULL || release == NULL)
        return fail("nativewindow_symbols", "%s", loader_error());

    android_egl = hybris_dlopen("/system/lib64/libEGL.so",
                                RTLD_NOW | RTLD_LOCAL);
    if (android_egl == NULL)
        return fail("android_egl_open", "%s", loader_error());
    get_native_buffer = (EGLClientBuffer (*)(const AHardwareBuffer *))
        hybris_dlsym(android_egl, "eglGetNativeClientBufferANDROID");
    if (get_native_buffer == NULL)
        return fail("native_buffer_symbol", "%s", loader_error());

    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listener < 0)
        return fail("socket", "%s", strerror(errno));
    memcpy(address.sun_path, path, strlen(path) + 1);
    unlink(path);
    umask(0077);
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listener, 1) != 0) {
        result = fail("listen", "%s", strerror(errno));
        goto out;
    }
    printf("READY socket=%s\n", path);
    fflush(stdout);
    do {
        peer = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    } while (peer < 0 && errno == EINTR);
    if (peer < 0) {
        result = fail("accept", "%s", strerror(errno));
        goto out;
    }
    if (recv_handle(peer, &buffer) != 0 || buffer == NULL) {
        result = fail("recv_handle", "%s", loader_error());
        goto out;
    }
    memset(&desc, 0, sizeof(desc));
    describe(buffer, &desc);
    if (desc.width != WIDTH || desc.height != HEIGHT || desc.layers != 1 ||
        desc.format != AHB_FORMAT_R8G8B8A8_UNORM || desc.stride < WIDTH ||
        (desc.usage & required_usage) != required_usage) {
        result = fail("describe",
                      "width=%u height=%u layers=%u format=%u stride=%u usage=0x%llx",
                      desc.width, desc.height, desc.layers, desc.format,
                      desc.stride, (unsigned long long)desc.usage);
        goto out;
    }
    printf("RECV width=%u height=%u layers=%u format=%u stride=%u usage=0x%llx\n",
           desc.width, desc.height, desc.layers, desc.format, desc.stride,
           (unsigned long long)desc.usage);

    display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    if (display == EGL_NO_DISPLAY) {
        result = fail("egl_get_platform_display", "egl_error=0x%x",
                      eglGetError());
        goto out;
    }
    if (!eglInitialize(display, &major, &minor)) {
        result = fail("egl_initialize", "egl_error=0x%x", eglGetError());
        goto out;
    }
    printf("EGL version=%d.%d vendor=%s\n", major, minor,
           eglQueryString(display, EGL_VENDOR));
    egl_extensions = eglQueryString(display, EGL_EXTENSIONS);
    if (!has_extension(egl_extensions, "EGL_KHR_image_base") ||
        !has_extension(egl_extensions, "EGL_ANDROID_image_native_buffer")) {
        result = fail("egl_extensions", "KHR_image_base=%d native_buffer=%d",
                      has_extension(egl_extensions, "EGL_KHR_image_base"),
                      has_extension(egl_extensions,
                                    "EGL_ANDROID_image_native_buffer"));
        goto out;
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(display, config_attributes, &config, 1, &count) ||
        count != 1) {
        result = fail("egl_choose_config", "count=%d egl_error=0x%x", count,
                      eglGetError());
        goto out;
    }
    surface = eglCreatePbufferSurface(display, config, surface_attributes);
    if (surface == EGL_NO_SURFACE) {
        result = fail("egl_create_pbuffer", "egl_error=0x%x", eglGetError());
        goto out;
    }
    context = eglCreateContext(display, config, EGL_NO_CONTEXT,
                               context_attributes);
    if (context == EGL_NO_CONTEXT) {
        result = fail("egl_create_context", "egl_error=0x%x", eglGetError());
        goto out;
    }
    if (!eglMakeCurrent(display, surface, surface, context)) {
        result = fail("egl_make_current", "egl_error=0x%x", eglGetError());
        goto out;
    }
    printf("GL renderer=%s version=%s\n", glGetString(GL_RENDERER),
           glGetString(GL_VERSION));
    gl_extensions = (const char *)glGetString(GL_EXTENSIONS);
    if (!has_extension(gl_extensions, "GL_OES_EGL_image")) {
        result = fail("gl_extensions", "GL_OES_EGL_image missing");
        goto out;
    }

    create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)
        eglGetProcAddress("eglDestroyImageKHR");
    if (create_image == NULL || destroy_image == NULL) {
        result = fail("egl_image_symbols", "create=%p destroy=%p",
                      (void *)create_image, (void *)destroy_image);
        goto out;
    }
    EGLClientBuffer client_buffer = get_native_buffer(buffer);
    if (client_buffer == NULL) {
        result = fail("native_buffer_conversion", "returned NULL");
        goto out;
    }
    image = create_image(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                         client_buffer, image_attributes);
    if (image == EGL_NO_IMAGE_KHR) {
        result = fail("egl_create_image", "egl_error=0x%x", eglGetError());
        goto out;
    }

    memset(detail, 0, sizeof(detail));
    if (sample_image(GL_TEXTURE_2D, image, pixels, &stage, detail,
                     sizeof(detail)) == 0) {
        puts("TARGET=GL_TEXTURE_2D RESULT=PASS");
    } else {
        printf("TARGET=GL_TEXTURE_2D RESULT=FAIL stage=%s detail=%s\n", stage,
               detail);
        if (!has_extension(gl_extensions, "GL_OES_EGL_image_external")) {
            result = fail("external_extension", "2D failed and extension missing");
            goto out;
        }
        memset(detail, 0, sizeof(detail));
        if (sample_image(GL_TEXTURE_EXTERNAL_OES, image, pixels, &stage, detail,
                         sizeof(detail)) != 0) {
            result = fail("external_sample", "stage=%s %s", stage, detail);
            goto out;
        }
        puts("TARGET=GL_TEXTURE_EXTERNAL_OES RESULT=PASS fallback_after_2D_failure=1");
    }
    if (write(peer, "P", 1) != 1) {
        result = fail("result_send", "%s", strerror(errno));
        goto out;
    }
    puts("RESULT=PASS transport=unix_socket import=EGL_NATIVE_BUFFER_ANDROID pixels=exact");
    result = 0;

out:
    if (display != EGL_NO_DISPLAY) {
        if (image != EGL_NO_IMAGE_KHR && destroy_image != NULL)
            destroy_image(display, image);
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (context != EGL_NO_CONTEXT)
            eglDestroyContext(display, context);
        if (surface != EGL_NO_SURFACE)
            eglDestroySurface(display, surface);
        eglTerminate(display);
    }
    if (buffer != NULL)
        release(buffer);
    if (peer >= 0)
        close(peer);
    if (listener >= 0)
        close(listener);
    unlink(path);
    /* hybris_dlclose aborts while unregistering TLS; process exit reclaims both handles. */
    return result;
}

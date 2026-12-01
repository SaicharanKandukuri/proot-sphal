#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define EGL_NATIVE_BUFFER_ANDROID 0x3140
#ifndef GL_RED
#define GL_RED 0x1903
#define GL_BLUE 0x1905
#endif
#ifndef GL_TEXTURE_SWIZZLE_R
#define GL_TEXTURE_SWIZZLE_R 0x8E42
#define GL_TEXTURE_SWIZZLE_B 0x8E44
#define GL_TEXTURE_SWIZZLE_A 0x8E45
#endif
#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif
#define SOCKET_PATH "/tmp/kwin-xcomposite-ahb.sock"

typedef struct AHardwareBuffer AHardwareBuffer;
typedef struct {
    uint32_t width, height, layers, format;
    uint64_t usage;
    uint32_t stride, rfu0;
    uint64_t rfu1;
} AHardwareBuffer_Desc;

extern void *hybris_dlopen(const char *, int);
extern void *hybris_dlsym(void *, const char *);

static GLuint shader(GLenum type, const char *source) {
    GLuint id = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(id, 1, &source, NULL);
    glCompileShader(id);
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = {0};
        glGetShaderInfoLog(id, sizeof(log), NULL, log);
        fprintf(stderr, "shader error: %s\n", log);
        return 0;
    }
    return id;
}

int main(int argc, char **argv) {
    const char *path = argc == 2 ? argv[1] : SOCKET_PATH;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    AHardwareBuffer *buffer = NULL;
    AHardwareBuffer_Desc desc = {0};
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    EGLImageKHR image = EGL_NO_IMAGE_KHR;
    PFNEGLCREATEIMAGEKHRPROC create_image = NULL;
    PFNEGLDESTROYIMAGEKHRPROC destroy_image = NULL;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bind_image = NULL;
    int listener = -1, peer = -1, result = 1, context_ready = 0;
    GLuint texture = 0, program = 0, vertex = 0, fragment = 0;
    static const GLfloat vertices[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    static const char vertex_source[] =
        "attribute vec2 position; varying vec2 uv;"
        "void main(){gl_Position=vec4(position,0,1);uv=position*0.5+0.5;}";
    static const char fragment_source[] =
        "precision highp float; varying vec2 uv; uniform sampler2D image;"
        "void main(){gl_FragColor=texture2D(image,uv);}";
    static const EGLint config_attributes[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
#ifdef ARGB_TEST
        EGL_ALPHA_SIZE, 8,
#endif
        EGL_NONE
    };
    static const EGLint pbuffer_attributes[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    static const EGLint context_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLConfig config;
    EGLint count = 0;
    uint8_t pixel[4] = {0};
    void *nativewindow, *android_egl;
    int (*recv_handle)(int, AHardwareBuffer **);
    void (*describe)(const AHardwareBuffer *, AHardwareBuffer_Desc *);
    void (*release)(AHardwareBuffer *);
    int (*lock_buffer)(AHardwareBuffer *, uint64_t, int32_t, const void *, void **);
    int (*unlock_buffer)(AHardwareBuffer *, int32_t *);
    EGLClientBuffer (*get_native_buffer)(const AHardwareBuffer *);

    if (argc > 2 || strlen(path) >= sizeof(address.sun_path)) return 2;
    nativewindow = hybris_dlopen("/system/lib64/libnativewindow.so", RTLD_NOW | RTLD_LOCAL);
    android_egl = hybris_dlopen("/system/lib64/libEGL.so", RTLD_NOW | RTLD_LOCAL);
    if (!nativewindow || !android_egl) { fputs("Android library load failed\n", stderr); return 1; }
    recv_handle = hybris_dlsym(nativewindow, "AHardwareBuffer_recvHandleFromUnixSocket");
    describe = hybris_dlsym(nativewindow, "AHardwareBuffer_describe");
    release = hybris_dlsym(nativewindow, "AHardwareBuffer_release");
    lock_buffer = hybris_dlsym(nativewindow, "AHardwareBuffer_lock");
    unlock_buffer = hybris_dlsym(nativewindow, "AHardwareBuffer_unlock");
    get_native_buffer = hybris_dlsym(android_egl, "eglGetNativeClientBufferANDROID");
    if (!recv_handle || !describe || !release || !lock_buffer ||
        !unlock_buffer || !get_native_buffer) {
        fputs("Android AHB symbol missing\n", stderr); return 1;
    }

    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listener < 0) goto out;
    memcpy(address.sun_path, path, strlen(path) + 1);
    unlink(path);
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) || listen(listener, 1)) goto out;
    printf("READY socket=%s\n", path);
    fflush(stdout);
    peer = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (peer < 0 || recv_handle(peer, &buffer) || !buffer) goto out;
    describe(buffer, &desc);
    printf("AHB %ux%u format=%u stride=%u usage=0x%llx\n", desc.width,
           desc.height, desc.format, desc.stride, (unsigned long long)desc.usage);
    fflush(stdout);
    if (desc.width != 64 || desc.height != 64 || desc.layers != 1 || desc.format !=
#ifdef ARGB_TEST
        5
#else
        2
#endif
    ) goto out;
    void *raw = NULL;
    int lock_result = lock_buffer(buffer, 3u << 2, -1, NULL, &raw);
    if (lock_result || !raw) {
        printf("guest CPU lock unavailable: %d\n", lock_result);
    } else {
        const uint8_t *bytes = raw;
        uint8_t source_rgb[3] = {bytes[0], bytes[1], bytes[2]};
        printf("raw first pixel=%02x %02x %02x %02x\n",
               bytes[0], bytes[1], bytes[2], bytes[3]);
        int32_t fence = -1;
        if (unlock_buffer(buffer, &fence)) goto out;
        if (fence >= 0) close(fence);
        if (source_rgb[0] !=
#ifdef ARGB_TEST
            0x10
#else
            0x56
#endif
            || source_rgb[1] !=
#ifdef ARGB_TEST
            0x20
#else
            0x34
#endif
            || source_rgb[2] !=
#ifdef ARGB_TEST
            0x40
#else
            0x12
#endif
        ) goto out;
    }

    display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL)) goto out;
    printf("EGL vendor=%s\n", eglQueryString(display, EGL_VENDOR));
    fflush(stdout);
    if (!eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(display, config_attributes, &config, 1, &count) || count != 1) goto out;
    surface = eglCreatePbufferSurface(display, config, pbuffer_attributes);
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attributes);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT ||
        !eglMakeCurrent(display, surface, surface, context)) goto out;
    context_ready = 1;
    printf("GL renderer=%s\n", glGetString(GL_RENDERER));
    fflush(stdout);
    create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    bind_image = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)
        eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!create_image || !destroy_image || !bind_image) goto out;
    EGLClientBuffer client_buffer = get_native_buffer(buffer);
    if (!client_buffer) goto out;
    image = create_image(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                         client_buffer, (const EGLint[]){EGL_NONE});
    if (image == EGL_NO_IMAGE_KHR) {
        fprintf(stderr, "eglCreateImageKHR error=0x%x\n", eglGetError());
        goto out;
    }
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    bind_image(GL_TEXTURE_2D, (GLeglImageOES)image);
    if (glGetError() != GL_NO_ERROR) { fputs("2D image bind failed\n", stderr); goto out; }
#ifndef ARGB_TEST
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
#endif
    if (glGetError() != GL_NO_ERROR) { fputs("texture swizzle failed\n", stderr); goto out; }
    vertex = shader(GL_VERTEX_SHADER, vertex_source);
    fragment = shader(GL_FRAGMENT_SHADER, fragment_source);
    if (!vertex || !fragment) goto out;
    program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "position");
    glLinkProgram(program);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) goto out;
    glViewport(0, 0, 1, 1);
    glDisable(GL_BLEND);
    glDisable(GL_DITHER);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "image"), 0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, vertices);
    glEnableVertexAttribArray(0);
    const uint8_t expected[2][4] = {
#ifdef ARGB_TEST
        {0x40, 0x20, 0x10, 0x80}, {0xa0, 0xb0, 0xc0, 0x40}
#else
        {0x12, 0x34, 0x56, 0xff}, {0xa0, 0xb0, 0xc0, 0xff}
#endif
    };
    for (int pass = 0; pass < 2; ++pass) {
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glFinish();
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        GLenum error = glGetError();
        printf("pass=%d sampled RGBA=%02x %02x %02x %02x gl_error=0x%x\n",
               pass, pixel[0], pixel[1], pixel[2], pixel[3], error);
        fflush(stdout);
        if (error != GL_NO_ERROR || abs((int)pixel[3] - expected[pass][3]) > 1 ||
            abs((int)pixel[0] - expected[pass][0]) > 1 ||
            abs((int)pixel[1] - expected[pass][1]) > 1 ||
            abs((int)pixel[2] - expected[pass][2]) > 1) goto out;
        if (pass == 0) {
            char signal;
            if (write(peer, "A", 1) != 1 || read(peer, &signal, 1) != 1 || signal != 'U') goto out;
#ifndef REUSE_TEXTURE
            glBindTexture(GL_TEXTURE_2D, 0);
            glDeleteTextures(1, &texture);
            texture = 0;
#endif
            destroy_image(display, image);
            image = create_image(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                 client_buffer, (const EGLint[]){EGL_NONE});
            if (image == EGL_NO_IMAGE_KHR) goto out;
#ifndef REUSE_TEXTURE
            glGenTextures(1, &texture);
#endif
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            bind_image(GL_TEXTURE_2D, (GLeglImageOES)image);
#ifndef ARGB_TEST
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
#endif
            GLenum rebind_error = glGetError();
            printf("fresh-image rebind gl_error=0x%x\n", rebind_error);
            fflush(stdout);
            if (rebind_error != GL_NO_ERROR) goto out;
        }
    }
    if (write(peer, "P", 1) != 1) goto out;
    puts("RESULT=PASS redirected_pixmap_to_guest_2d_texture repaint=visible");
    result = 0;
out:
    if (result) fprintf(stderr, "RESULT=FAIL egl_error=0x%x gl_error=0x%x\n",
                        eglGetError(), context_ready ? glGetError() : 0);
    if (texture) glDeleteTextures(1, &texture);
    if (program) glDeleteProgram(program);
    if (fragment) glDeleteShader(fragment);
    if (vertex) glDeleteShader(vertex);
    if (image != EGL_NO_IMAGE_KHR && destroy_image) destroy_image(display, image);
    if (display != EGL_NO_DISPLAY) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        eglTerminate(display);
    }
    if (buffer) release(buffer);
    if (peer >= 0) close(peer);
    if (listener >= 0) close(listener);
    unlink(path);
    return result;
}

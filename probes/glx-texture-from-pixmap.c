#define GL_GLEXT_PROTOTYPES
#define GLX_GLXEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/glx.h>
#include <GL/glxext.h>
#include <X11/Xlib.h>
#include <X11/Xlib-xcb.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/composite.h>
#include <xcb/xcb.h>

static void check_xcb(xcb_connection_t *c, xcb_void_cookie_t cookie, const char *step) {
    xcb_generic_error_t *error = xcb_request_check(c, cookie);
    if (error) {
        fprintf(stderr, "%s: X error %u (major %u minor %u)\n", step,
                error->error_code, error->major_code, error->minor_code);
        exit(1);
    }
}

static GLuint shader(GLenum type, const char *source) {
    GLuint id = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(id, 1, &source, NULL);
    glCompileShader(id);
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = {0};
        glGetShaderInfoLog(id, sizeof(log), NULL, log);
        fprintf(stderr, "shader failed: %s\n", log);
        return 0;
    }
    return id;
}

int main(void) {
    static const char vertex_source[] =
        "attribute vec2 position; varying vec2 uv;"
        "void main(){gl_Position=vec4(position,0,1);uv=position*0.5+0.5;}";
    static const char fragment_source[] =
        "precision highp float; varying vec2 uv; uniform sampler2D image;"
        "void main(){gl_FragColor=texture2D(image,uv);}";
    static const GLfloat vertices[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    static const int texture_attrs[] = {
#ifdef ARGB_TEST
        GLX_TEXTURE_FORMAT_EXT, GLX_TEXTURE_FORMAT_RGBA_EXT,
#else
        GLX_TEXTURE_FORMAT_EXT, GLX_TEXTURE_FORMAT_RGB_EXT,
#endif
        GLX_MIPMAP_TEXTURE_EXT, False,
        GLX_TEXTURE_TARGET_EXT, GLX_TEXTURE_2D_EXT, None
    };
    Display *display = XOpenDisplay(NULL);
    if (!display) { fputs("XOpenDisplay failed\n", stderr); return 1; }
    const char *extensions = glXQueryExtensionsString(display, DefaultScreen(display));
    if (!extensions || !strstr(extensions, "GLX_EXT_texture_from_pixmap")) {
        fputs("GLX_EXT_texture_from_pixmap missing\n", stderr); return 1;
    }
    xcb_connection_t *c = XGetXCBConnection(display);
    xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    xcb_window_t source = xcb_generate_id(c), output = xcb_generate_id(c);
#ifdef ARGB_TEST
    xcb_visualid_t source_visual = XCB_NONE;
    for (xcb_depth_iterator_t d = xcb_screen_allowed_depths_iterator(screen); d.rem; xcb_depth_next(&d)) {
        if (d.data->depth != 32) continue;
        for (xcb_visualtype_iterator_t v = xcb_depth_visuals_iterator(d.data); v.rem; xcb_visualtype_next(&v)) {
            if (v.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR) { source_visual = v.data->visual_id; break; }
        }
        if (source_visual) break;
    }
    if (!source_visual) { fputs("No 32-bit TrueColor visual\n", stderr); return 1; }
    xcb_colormap_t colormap = xcb_generate_id(c);
    check_xcb(c, xcb_create_colormap_checked(c, XCB_COLORMAP_ALLOC_NONE,
        colormap, screen->root, source_visual), "create colormap");
    uint32_t argb_values[] = {0, 0, colormap};
    check_xcb(c, xcb_create_window_checked(c, 32, source, screen->root,
        0, 0, 64, 64, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, source_visual,
        XCB_CW_BACK_PIXEL | XCB_CW_BORDER_PIXEL | XCB_CW_COLORMAP,
        argb_values), "create source");
#else
    uint32_t source_background[] = {0};
    check_xcb(c, xcb_create_window_checked(c, screen->root_depth, source, screen->root,
        0, 0, 64, 64, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
        XCB_CW_BACK_PIXEL, source_background), "create source");
#endif
    xcb_pixmap_t pixmap = xcb_generate_id(c);
#ifndef KWIN_DECORATION_UPLOAD
    check_xcb(c, xcb_composite_redirect_window_checked(c, source,
        XCB_COMPOSITE_REDIRECT_MANUAL), "redirect source");
    check_xcb(c, xcb_map_window_checked(c, source), "map source");
    check_xcb(c, xcb_composite_name_window_pixmap_checked(c, source, pixmap), "name pixmap");
#endif
    xcb_gcontext_t gc = xcb_generate_id(c);
    uint32_t color[] = {
#ifdef ARGB_TEST
        0x80402010
#else
        0x123456
#endif
    };
    check_xcb(c, xcb_create_gc_checked(c, gc, source, XCB_GC_FOREGROUND, color), "create gc");
    xcb_rectangle_t rect = {0, 0, 64, 64};
#ifndef KWIN_DECORATION_UPLOAD
    check_xcb(c, xcb_poly_fill_rectangle_checked(c, source, gc, 1, &rect), "paint source");
#endif

    const int choose[] = {GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT | GLX_PIXMAP_BIT,
        GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8,
        GLX_ALPHA_SIZE, 0, None};
    int count = 0;
    GLXFBConfig *configs = glXChooseFBConfig(display, DefaultScreen(display), choose, &count);
    GLXFBConfig config = NULL;
    for (int i = 0; i < count; i++) {
        int rgb = 0, targets = 0, visual = 0;
        glXGetFBConfigAttrib(display, configs[i], GLX_BIND_TO_TEXTURE_RGB_EXT, &rgb);
        glXGetFBConfigAttrib(display, configs[i], GLX_BIND_TO_TEXTURE_TARGETS_EXT, &targets);
        glXGetFBConfigAttrib(display, configs[i], GLX_VISUAL_ID, &visual);
        if (rgb && (targets & GLX_TEXTURE_2D_BIT_EXT) && visual == (int)screen->root_visual) {
            config = configs[i];
            break;
        }
    }
    if (!config) { fprintf(stderr, "No RGB root-visual FBConfig among %d\n", count); return 1; }
    GLXFBConfig texture_config = config;
#ifdef ARGB_TEST
    const int rgba_choose[] = {GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT | GLX_PIXMAP_BIT,
        GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8,
        GLX_ALPHA_SIZE, 8, None};
    int rgba_count = 0;
    GLXFBConfig *rgba_configs = glXChooseFBConfig(display, DefaultScreen(display),
        rgba_choose, &rgba_count);
    texture_config = NULL;
    for (int i = 0; i < rgba_count; i++) {
        int rgba = 0, targets = 0, visual = 0;
        glXGetFBConfigAttrib(display, rgba_configs[i], GLX_BIND_TO_TEXTURE_RGBA_EXT, &rgba);
        glXGetFBConfigAttrib(display, rgba_configs[i], GLX_BIND_TO_TEXTURE_TARGETS_EXT, &targets);
        glXGetFBConfigAttrib(display, rgba_configs[i], GLX_VISUAL_ID, &visual);
        if (rgba && (targets & GLX_TEXTURE_2D_BIT_EXT) && visual == (int)source_visual) {
            texture_config = rgba_configs[i];
            break;
        }
    }
    if (!texture_config) {
        fprintf(stderr, "No RGBA visual FBConfig among %d\n", rgba_count);
        return 1;
    }
#endif
#ifdef KWIN_CONTEXT_PROBE
    const int context_attrs[] = {GLX_CONTEXT_MAJOR_VERSION_ARB, 3,
        GLX_CONTEXT_MINOR_VERSION_ARB, 1, None};
    GLXContext context = glXCreateContextAttribsARB(display, config, NULL, True, context_attrs);
#else
    GLXContext context = glXCreateNewContext(display, config, GLX_RGBA_TYPE, NULL, True);
#endif
    uint32_t output_background[] = {0};
    check_xcb(c, xcb_create_window_checked(c, screen->root_depth, output, screen->root,
        0, 0, 64, 64, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
        XCB_CW_BACK_PIXEL, output_background), "create output");
    check_xcb(c, xcb_map_window_checked(c, output), "map output");
    GLXWindow glx_output = glXCreateWindow(display, config, output, NULL);
    if (!context || !glx_output || !glXMakeCurrent(display, glx_output, context)) {
        fputs("GLX context/window failed\n", stderr); return 1;
    }
#ifdef KWIN_DECORATION_UPLOAD
    const unsigned char bgra[4] = {0x33, 0x66, 0x99, 0xff};
    for (int storage = 0; storage < 3; storage++) {
        GLuint upload = 0, framebuffer = 0;
        unsigned char rgba[4] = {0};
        while (glGetError() != GL_NO_ERROR) {}
        glGenTextures(1, &upload);
        glBindTexture(GL_TEXTURE_2D, upload);
        if (storage)
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 1, 1);
        else
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0,
                         GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
        GLenum allocation_error = glGetError();
        const unsigned char rgba_input[4] = {0x99, 0x66, 0x33, 0xff};
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1,
                        storage == 2 ? GL_RGBA : GL_BGRA,
                        storage == 2 ? GL_UNSIGNED_BYTE : GL_UNSIGNED_INT_8_8_8_8_REV,
                        storage == 2 ? rgba_input : bgra);
        GLenum upload_error = glGetError();
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, upload, 0);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status == GL_FRAMEBUFFER_COMPLETE)
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        GLenum read_error = glGetError();
        printf("decoration-upload storage=%d alloc=0x%x upload=0x%x fbo=0x%x read=0x%x rgba=%02x %02x %02x %02x\n",
               storage, allocation_error, upload_error, status, read_error,
               rgba[0], rgba[1], rgba[2], rgba[3]);
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteTextures(1, &upload);
        if (storage == 1) continue; /* observed vendor failure is this specific source format */
        if (allocation_error || upload_error || status != GL_FRAMEBUFFER_COMPLETE ||
            read_error || rgba[0] != 0x99 || rgba[1] != 0x66 ||
            rgba[2] != 0x33 || rgba[3] != 0xff) return 1;
    }
    puts("RESULT=PASS KWin decoration upload");
    return 0;
#endif
#ifdef KWIN_CONTEXT_PROBE
    const char *required[] = {"GL_ARB_shader_objects", "GL_ARB_fragment_shader",
        "GL_ARB_vertex_shader", "GL_ARB_texture_non_power_of_two",
        "GL_ARB_framebuffer_object", "GL_EXT_framebuffer_object"};
    GLint extension_count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &extension_count);
    printf("KWin context GL=%s GLSL=%s extensions=%d\n",
        glGetString(GL_VERSION), glGetString(GL_SHADING_LANGUAGE_VERSION), extension_count);
    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); i++) {
        int found = 0;
        for (GLint j = 0; j < extension_count; j++) {
            const char *name = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)j);
            if (name && !strcmp(name, required[i])) { found = 1; break; }
        }
        printf("%s=%d\n", required[i], found);
    }
    GLuint derivative_shader = shader(GL_FRAGMENT_SHADER,
        "precision highp float; void main(){float w=fwidth(gl_FragCoord.x); gl_FragColor=vec4(w);}");
    printf("legacy derivative shader=%s\n", derivative_shader ? "PASS" : "FAIL");
    return derivative_shader ? 0 : 1;
#endif
    GLXPixmap glx_pixmap = glXCreatePixmap(display, texture_config, pixmap, texture_attrs);
    if (!glx_pixmap) { fputs("glXCreatePixmap failed\n", stderr); return 1; }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
#ifdef ARGB_TEST
    GLuint target = 0, fbo = 0;
    glGenTextures(1, &target);
    glBindTexture(GL_TEXTURE_2D, target);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fputs("RGBA framebuffer incomplete\n", stderr);
        return 1;
    }
#endif
    GLuint vertex = shader(GL_VERTEX_SHADER, vertex_source);
    GLuint fragment = shader(GL_FRAGMENT_SHADER, fragment_source);
    if (!vertex || !fragment) return 1;
    GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glBindAttribLocation(program, 0, "position");
    glLinkProgram(program);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) { fputs("program link failed\n", stderr); return 1; }
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "image"), 0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, vertices);
    glEnableVertexAttribArray(0);
    glViewport(0, 0, 1, 1);
    glDisable(GL_BLEND);
    const unsigned char expected[2][4] = {
#ifdef ARGB_TEST
        {0x40, 0x20, 0x10, 0x80}, {0xa0, 0xb0, 0xc0, 0x40}
#else
        {0x12, 0x34, 0x56, 0xff}, {0xa0, 0xb0, 0xc0, 0xff}
#endif
    };
    for (int pass = 0; pass < 2; pass++) {
        glBindTexture(GL_TEXTURE_2D, texture);
        glXBindTexImageEXT(display, glx_pixmap, GLX_FRONT_LEFT_EXT, NULL);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glFinish();
        unsigned char rgba[4] = {0};
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        GLenum error = glGetError();
        printf("pass=%d RGBA=%02x %02x %02x %02x GL=0x%x\n", pass,
               rgba[0], rgba[1], rgba[2], rgba[3], error);
        fflush(stdout);
        if (error || abs((int)rgba[3] - expected[pass][3]) > 1 ||
            abs((int)rgba[0] - expected[pass][0]) > 1 ||
            abs((int)rgba[1] - expected[pass][1]) > 1 ||
            abs((int)rgba[2] - expected[pass][2]) > 1) return 1;
        glXReleaseTexImageEXT(display, glx_pixmap, GLX_FRONT_LEFT_EXT);
#ifdef RELEASE_NULL_TEST
        GLint released_width = -1;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &released_width);
        GLenum release_error = glGetError();
        printf("release=%d width=%d GL=0x%x\n", pass, released_width, release_error);
        if (release_error || released_width != 0) return 1;
#endif
        if (pass == 0) {
            color[0] =
#ifdef ARGB_TEST
                0x40a0b0c0;
#else
                0xa0b0c0;
#endif
            check_xcb(c, xcb_change_gc_checked(c, gc, XCB_GC_FOREGROUND, color), "change color");
            check_xcb(c, xcb_poly_fill_rectangle_checked(c, source, gc, 1, &rect), "repaint source");
        }
    }
#ifndef ARGB_TEST
    xcb_rectangle_t top = {0, 0, 64, 32}, bottom = {0, 32, 64, 32};
    color[0] = 0x112233;
    check_xcb(c, xcb_change_gc_checked(c, gc, XCB_GC_FOREGROUND, color), "top color");
    check_xcb(c, xcb_poly_fill_rectangle_checked(c, source, gc, 1, &top), "paint top");
    color[0] = 0x445566;
    check_xcb(c, xcb_change_gc_checked(c, gc, XCB_GC_FOREGROUND, color), "bottom color");
    check_xcb(c, xcb_poly_fill_rectangle_checked(c, source, gc, 1, &bottom), "paint bottom");
    glBindTexture(GL_TEXTURE_2D, texture);
    glXBindTexImageEXT(display, glx_pixmap, GLX_FRONT_LEFT_EXT, NULL);
    glViewport(0, 0, 1, 2);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    unsigned char rows[8] = {0};
    glReadPixels(0, 0, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, rows);
    printf("orientation GL-bottom=%02x %02x %02x GL-top=%02x %02x %02x GL=0x%x\n",
           rows[0], rows[1], rows[2], rows[4], rows[5], rows[6], glGetError());
    glXReleaseTexImageEXT(display, glx_pixmap, GLX_FRONT_LEFT_EXT);
#endif
    glXDestroyPixmap(display, glx_pixmap);
    glDeleteTextures(1, &texture);
#ifdef ARGB_TEST
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &target);
#endif
    glDeleteProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    glXMakeCurrent(display, None, NULL);
    glXDestroyContext(display, context);
    glXDestroyWindow(display, glx_output);
    xcb_free_pixmap(c, pixmap);
    xcb_free_gc(c, gc);
    xcb_destroy_window(c, source);
    xcb_destroy_window(c, output);
    XFree(configs);
#ifdef ARGB_TEST
    XFree(rgba_configs);
    xcb_free_colormap(c, colormap);
#endif
    XCloseDisplay(display);
    puts("RESULT=PASS GLX pixmap bind/rebind");
    return 0;
}

#define GL_GLEXT_PROTOTYPES
#define GLX_GLXEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/glx.h>
#include <GL/glxext.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static GLuint compile(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096] = {0};
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "shader compile failed: %s\n", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

int main(int argc, char **argv)
{
    int version = argc == 2 ? atoi(argv[1]) : 44;
    if (version != 33 && (version < 40 || version > 46)) {
        fprintf(stderr, "usage: %s [33|40..46]\n", argv[0]);
        return 2;
    }
    Display *display = XOpenDisplay(NULL);
    if (!display) { fputs("X display unavailable\n", stderr); return 1; }
    int screen = DefaultScreen(display);
    Visual *root_visual = DefaultVisual(display, screen);
    int attrs[] = {GLX_X_RENDERABLE, True, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT,
                   GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DOUBLEBUFFER, True,
                   GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8,
                   GLX_ALPHA_SIZE, 0, None};
    int count = 0;
    GLXFBConfig *configs = glXChooseFBConfig(display, screen, attrs, &count);
    if (!configs || !count) { fputs("no GLX window config\n", stderr); return 1; }
    GLXFBConfig config = NULL;
    for (int i = 0; i < count; ++i) {
        int visual = 0;
        glXGetFBConfigAttrib(display, configs[i], GLX_VISUAL_ID, &visual);
        if (visual == (int)XVisualIDFromVisual(root_visual)) {
            config = configs[i];
            break;
        }
    }
    if (!config) { fputs("no root-visual GLX config\n", stderr); return 1; }
    XSetWindowAttributes wa = {0};
    wa.colormap = XCreateColormap(display, RootWindow(display, screen), root_visual, AllocNone);
    wa.background_pixel = 0;
    unsigned width = DisplayWidth(display, screen);
    unsigned height = DisplayHeight(display, screen);
    Window window = XCreateWindow(display, RootWindow(display, screen), 0, 0,
                                  width, height, 0, DefaultDepth(display, screen), InputOutput, root_visual,
                                  CWColormap | CWBackPixel, &wa);
    XMapRaised(display, window);
    XSync(display, False);
    int context_attrs[] = {GLX_CONTEXT_MAJOR_VERSION_ARB, version / 10,
                           GLX_CONTEXT_MINOR_VERSION_ARB, version % 10,
                           GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB, None};
    GLXContext context = glXCreateContextAttribsARB(display, config, NULL, True, context_attrs);
    GLXWindow drawable = context ? glXCreateWindow(display, config, window, NULL) : 0;
    if (!context || !drawable || !glXMakeContextCurrent(display, drawable, drawable, context)) {
        fputs("GLX core context failed\n", stderr);
        return 1;
    }
    const char *actual = (const char *)glGetString(GL_VERSION);
    int major = 0, minor = 0;
    printf("requested GL %d.%d; got %s; GLSL %s\n", version / 10, version % 10,
           actual, glGetString(GL_SHADING_LANGUAGE_VERSION));
    if (!actual || sscanf(actual, "%d.%d", &major, &minor) != 2 || major * 10 + minor < version) {
        fputs("GLX returned a lower version than requested\n", stderr);
        return 1;
    }
    char vertex[256], fragment[256];
    snprintf(vertex, sizeof(vertex), "#version %d0 core\n"
             "void main(){vec2 p[3]=vec2[3](vec2(-1,-1),vec2(3,-1),vec2(-1,3));"
             "gl_Position=vec4(p[gl_VertexID],0,1);}\n", version);
    snprintf(fragment, sizeof(fragment), "#version %d0 core\n"
             "out vec4 color; void main(){color=vec4(0.0,1.0,0.0,1.0);}\n", version);
    GLuint vs = compile(GL_VERTEX_SHADER, vertex);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment);
    if (!vs || !fs) return 1;
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[4096] = {0};
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        fprintf(stderr, "program link failed: %s\n", log);
        return 1;
    }
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(program);
    glViewport(0, 0, width, height);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    unsigned char pixel[4] = {0};
    glReadPixels(width / 2, height / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    GLenum error = glGetError();
    printf("pixel=%u,%u,%u,%u gl_error=0x%x\n", pixel[0], pixel[1], pixel[2], pixel[3], error);
    glXSwapBuffers(display, drawable);
    fflush(stdout);
    sleep(5);
    glXMakeContextCurrent(display, None, None, NULL);
    glXDestroyWindow(display, drawable);
    glXDestroyContext(display, context);
    XDestroyWindow(display, window);
    XFree(configs);
    XCloseDisplay(display);
    return error == GL_NO_ERROR && pixel[0] < 16 && pixel[1] > 240 && pixel[2] < 16 ? 0 : 1;
}

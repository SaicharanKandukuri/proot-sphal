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

static GLuint shader(GLenum type, const char *source) {
  GLuint object = glCreateShader(type);
  glShaderSource(object, 1, &source, NULL);
  glCompileShader(object);
  GLint compiled = 0;
  glGetShaderiv(object, GL_COMPILE_STATUS, &compiled);
  if (!compiled) {
    char log[2048] = {0};
    glGetShaderInfoLog(object, sizeof(log), NULL, log);
    fprintf(stderr, "shader failed: %s\n", log);
    glDeleteShader(object);
    return 0;
  }
  return object;
}

int main(int argc, char **argv) {
  int version = argc == 2 ? atoi(argv[1]) : 21;
  if (argc > 2 ||
      ((version < 10 || version > 15) && version != 20 && version != 21 &&
       version != 30 && version != 31 && version != 32)) {
    fprintf(stderr, "usage: %s [10..15|20|21|30|31|32]\n", argv[0]);
    return 2;
  }
  Display *display = XOpenDisplay(NULL);
  if (!display) {
    fputs("X display unavailable\n", stderr);
    return 1;
  }
  int screen = DefaultScreen(display);
  Visual *visual = DefaultVisual(display, screen);
  int attrs[] = {GLX_X_RENDERABLE,
                 True,
                 GLX_DRAWABLE_TYPE,
                 GLX_WINDOW_BIT,
                 GLX_RENDER_TYPE,
                 GLX_RGBA_BIT,
                 GLX_DOUBLEBUFFER,
                 True,
                 GLX_RED_SIZE,
                 8,
                 GLX_GREEN_SIZE,
                 8,
                 GLX_BLUE_SIZE,
                 8,
                 None};
  int count = 0;
  GLXFBConfig *configs = glXChooseFBConfig(display, screen, attrs, &count);
  GLXFBConfig config = NULL;
  for (int i = 0; configs && i < count; ++i) {
    int id = 0;
    glXGetFBConfigAttrib(display, configs[i], GLX_VISUAL_ID, &id);
    if (id == (int)XVisualIDFromVisual(visual)) {
      config = configs[i];
      break;
    }
  }
  if (!config) {
    fputs("no root-visual GLX config\n", stderr);
    return 1;
  }
  XSetWindowAttributes wa = {0};
  wa.colormap =
      XCreateColormap(display, RootWindow(display, screen), visual, AllocNone);
  wa.background_pixel = 0;
  unsigned width = DisplayWidth(display, screen);
  unsigned height = DisplayHeight(display, screen);
  Window window =
      XCreateWindow(display, RootWindow(display, screen), 0, 0, width, height,
                    0, DefaultDepth(display, screen), InputOutput, visual,
                    CWColormap | CWBackPixel, &wa);
  XMapRaised(display, window);
  XSync(display, False);
  int context_attrs[] = {GLX_CONTEXT_MAJOR_VERSION_ARB,
                         version / 10,
                         GLX_CONTEXT_MINOR_VERSION_ARB,
                         version % 10,
                         GLX_CONTEXT_PROFILE_MASK_ARB,
                         GLX_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB,
                         None};
  if (version < 32)
    context_attrs[4] = None;
  GLXContext context =
      glXCreateContextAttribsARB(display, config, NULL, True, context_attrs);
  GLXWindow drawable =
      context ? glXCreateWindow(display, config, window, NULL) : 0;
  if (!context || !drawable ||
      !glXMakeContextCurrent(display, drawable, drawable, context)) {
    fputs("GLX compatibility context failed\n", stderr);
    return 1;
  }
  const char *actual = (const char *)glGetString(GL_VERSION);
  int actual_major = 0, actual_minor = 0;
  if (!actual || sscanf(actual, "%d.%d", &actual_major, &actual_minor) != 2 ||
      actual_major < version / 10 ||
      (actual_major == version / 10 && actual_minor < version % 10)) {
    fprintf(stderr, "requested GL %d.%d, got %s\n", version / 10, version % 10,
            actual ? actual : "(null)");
    return 1;
  }
  printf("requested GL %d.%d; got %s; GLSL %s\n", version / 10, version % 10,
         actual,
         version < 20 ? "n/a"
                      : (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION));

  glViewport(0, 0, width, height);
  if (version < 20) {
    glBegin(GL_TRIANGLES);
    glColor3f(0.f, 1.f, 0.f);
    glVertex2f(-1.f, -1.f);
    glVertex2f(3.f, -1.f);
    glVertex2f(-1.f, 3.f);
    glEnd();
  } else {
    int glsl = version == 20   ? 110
               : version == 21 ? 120
               : version == 30 ? 130
               : version == 31 ? 140
                               : 150;
    char vertex[256], fragment[256];
    snprintf(vertex, sizeof(vertex),
             "#version %d\n%s vec2 position;\n"
             "void main(){gl_Position=vec4(position,0.0,1.0);}\n",
             glsl, glsl < 130 ? "attribute" : "in");
    snprintf(fragment, sizeof(fragment),
             "#version %d\n%s"
             "void main(){%s=vec4(0.0,1.0,0.0,1.0);}\n",
             glsl, glsl < 130 ? "" : "out vec4 color;\n",
             glsl < 130 ? "gl_FragColor" : "color");
    GLuint vs = shader(GL_VERTEX_SHADER, vertex);
    GLuint fs = shader(GL_FRAGMENT_SHADER, fragment);
    if (!vs || !fs)
      return 1;
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glBindAttribLocation(program, 0, "position");
    glLinkProgram(program);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
      char log[2048] = {0};
      glGetProgramInfoLog(program, sizeof(log), NULL, log);
      fprintf(stderr, "program link failed: %s\n", log);
      return 1;
    }
    GLuint vao = 0;
    if (version >= 30) {
      glGenVertexArrays(1, &vao);
      glBindVertexArray(vao);
    }
    const GLfloat triangle[] = {-1.f, -1.f, 3.f, -1.f, -1.f, 3.f};
    GLuint vbo = 0;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(triangle), triangle, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
    glEnableVertexAttribArray(0);
    glUseProgram(program);
    glDrawArrays(GL_TRIANGLES, 0, 3);
  }
  unsigned char pixel[4] = {0};
  glReadPixels(width / 2, height / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
  GLenum error = glGetError();
  printf("pixel=%u,%u,%u,%u gl_error=0x%x\n", pixel[0], pixel[1], pixel[2],
         pixel[3], error);
  glXSwapBuffers(display, drawable);
  fflush(stdout);
  sleep(1);
  glXMakeContextCurrent(display, None, None, NULL);
  glXDestroyWindow(display, drawable);
  glXDestroyContext(display, context);
  XDestroyWindow(display, window);
  XFree(configs);
  XCloseDisplay(display);
  return error == GL_NO_ERROR && pixel[0] < 16 && pixel[1] > 240 &&
                 pixel[2] < 16
             ? 0
             : 1;
}

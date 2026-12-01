#include <GL/gl.h>
#include <GLFW/glfw3.h>

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    Dl_info info;
    if (!dladdr((const void *)glfwInit, &info) ||
        !strstr(info.dli_fname, "/lib/zenfox/")) {
        fputs("GLFW did not resolve to ZenFox\n", stderr);
        return 1;
    }
    printf("GLFW: %s\n", info.dli_fname);
    for (int cycle = 0; cycle < 5; ++cycle) {
        if (!glfwInit()) {
            const char *message = NULL;
            int error = glfwGetError(&message);
            fprintf(stderr, "cycle %d: glfwInit failed: 0x%x %s\n",
                    cycle + 1, error, message ? message : "");
            return 1;
        }
        GLFWmonitor *monitor = glfwGetPrimaryMonitor();
        const GLFWvidmode *mode = monitor ? glfwGetVideoMode(monitor) : NULL;
        if (!mode) {
            fprintf(stderr, "cycle %d: no monitor mode\n", cycle + 1);
            return 1;
        }
        GLFWwindow *window = glfwCreateWindow(mode->width, mode->height,
                                               "ZenFox GLFW probe", monitor, NULL);
        if (!window) {
            const char *message = NULL;
            int error = glfwGetError(&message);
            fprintf(stderr, "cycle %d: glfwCreateWindow failed: 0x%x %s\n",
                    cycle + 1, error, message ? message : "");
            return 1;
        }
        glfwMakeContextCurrent(window);
        for (int frame = 0; frame < 180; ++frame) {
            glClearColor(0.3f, 0.1f, 0.5f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glfwSwapBuffers(window);
            glfwPollEvents();
            usleep(16000);
        }
        int gl_error = glGetError();
        if (gl_error != GL_NO_ERROR) {
            fprintf(stderr, "cycle %d: GL error 0x%x\n", cycle + 1, gl_error);
            return 1;
        }
        glfwDestroyWindow(window);
        glfwTerminate();
        printf("GLFW fullscreen lifecycle %d/5 passed\n", cycle + 1);
    }
    return 0;
}

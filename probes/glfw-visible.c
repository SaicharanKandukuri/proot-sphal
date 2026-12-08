#include <GL/gl.h>
#include <GLFW/glfw3.h>
#include <xcb/xcb.h>

#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    int no_api = getenv("GLFW_NO_API_TEST") != NULL;
    int no_swap = getenv("GLFW_NO_SWAP_TEST") != NULL;
    int frames = getenv("GLFW_FRAME_COUNT") ? atoi(getenv("GLFW_FRAME_COUNT")) : 180;
    if (frames < 1 || frames > 180) {
        fputs("GLFW_FRAME_COUNT must be between 1 and 180\n", stderr);
        return 2;
    }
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
        if (no_api) glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        if (getenv("GLFW_GL3_TEST")) glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        GLFWwindow *window = glfwCreateWindow(mode->width, mode->height,
                                               "ZenFox GLFW probe", monitor, NULL);
        if (!window) {
            const char *message = NULL;
            int error = glfwGetError(&message);
            fprintf(stderr, "cycle %d: glfwCreateWindow failed: 0x%x %s\n",
                    cycle + 1, error, message ? message : "");
            return 1;
        }
        if (!no_api) glfwMakeContextCurrent(window);
        for (int frame = 0; frame < frames; ++frame) {
            if (!no_api) {
                glClearColor(0.3f, 0.1f, 0.5f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                if (!no_swap) glfwSwapBuffers(window);
            }
            glfwPollEvents();
            usleep(16000);
        }
        int gl_error = no_api ? GL_NO_ERROR : glGetError();
        if (gl_error != GL_NO_ERROR) {
            fprintf(stderr, "cycle %d: GL error 0x%x\n", cycle + 1, gl_error);
            return 1;
        }
        xcb_connection_t *before = xcb_connect(NULL, NULL);
        int before_error = xcb_connection_has_error(before);
        xcb_disconnect(before);
        if (before_error) {
            fprintf(stderr, "cycle %d: XCB reconnect before teardown failed: %d\n",
                    cycle + 1, before_error);
            return 1;
        }
        glfwDestroyWindow(window);
        glfwTerminate();
        xcb_connection_t *connection = xcb_connect(NULL, NULL);
        int connection_errno = errno;
        int connection_error = xcb_connection_has_error(connection);
        xcb_disconnect(connection);
        if (connection_error) {
            fprintf(stderr, "cycle %d: XCB reconnect failed: %d errno=%d\n",
                    cycle + 1, connection_error, connection_errno);
            return 1;
        }
        printf("GLFW fullscreen lifecycle %d/5 passed\n", cycle + 1);
    }
    return 0;
}

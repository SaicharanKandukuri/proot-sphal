#include <GL/gl.h>
#include <GL/glu.h>
#include <GL/glut.h>

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int zenfox(const char *name, const void *symbol)
{
    Dl_info info;
    if (!dladdr(symbol, &info) || !strstr(info.dli_fname, "/lib/zenfox/")) {
        fprintf(stderr, "%s did not resolve to ZenFox\n", name);
        return 0;
    }
    printf("%s: %s\n", name, info.dli_fname);
    return 1;
}

int main(int argc, char **argv)
{
    if (!zenfox("GL", (const void *)glClear) ||
        !zenfox("GLU", (const void *)gluPerspective) ||
        !zenfox("GLUT", (const void *)glutCreateWindow))
        return 1;
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_RGBA | GLUT_DOUBLE | GLUT_DEPTH);
    int width = glutGet(GLUT_SCREEN_WIDTH);
    int height = glutGet(GLUT_SCREEN_HEIGHT);
    if (width <= 0 || height <= 0) return 1;
    glutInitWindowSize(width, height);
    int window = glutCreateWindow("ZenFox GLU/GLUT probe");
    if (!window) return 1;
    glutFullScreen();
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(60.0, (double)width / height, 0.1, 100.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, -3.0f);
    glClearColor(0.1f, 0.2f, 0.3f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glutSolidTeapot(0.6);
    int error = glGetError();
    glutSwapBuffers();
    sleep(5);
    glutDestroyWindow(window);
    if (error != GL_NO_ERROR) {
        fprintf(stderr, "GL error: 0x%x\n", error);
        return 1;
    }
    puts("GLU/GLUT fullscreen render passed");
    return 0;
}

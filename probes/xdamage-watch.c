#include <X11/Xlib.h>
#include <X11/extensions/Xdamage.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    Display *display = XOpenDisplay(NULL);
    if (!display) return 1;
    int event_base, error_base;
    if (!XDamageQueryExtension(display, &event_base, &error_base)) return 1;
    Window window = strtoul(argv[1], NULL, 0);
    XSelectInput(display, window, StructureNotifyMask);
    Damage damage = XDamageCreate(display, window, XDamageReportNonEmpty);
    XSync(display, False);
    for (;;) {
        XEvent event;
        XNextEvent(display, &event);
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (event.type == event_base + XDamageNotify) {
            printf("%ld.%09ld damage\n", now.tv_sec, now.tv_nsec);
            XDamageSubtract(display, damage, None, None);
        } else if (event.type == ConfigureNotify) {
            XConfigureEvent *configure = &event.xconfigure;
            printf("%ld.%09ld configure %d,%d %dx%d\n", now.tv_sec, now.tv_nsec,
                   configure->x, configure->y, configure->width, configure->height);
        }
        fflush(stdout);
    }
}

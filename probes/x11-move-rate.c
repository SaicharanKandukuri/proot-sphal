#define _POSIX_C_SOURCE 200809L

#include <X11/Xlib.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int errors;

static int on_x_error(Display *display, XErrorEvent *event) {
    char message[128];
    XGetErrorText(display, event->error_code, message, sizeof(message));
    fprintf(stderr, "X error: %s (request %u)\n", message, event->request_code);
    errors++;
    return 0;
}

static unsigned long number(const char *value, unsigned long limit) {
    char *end;
    errno = 0;
    unsigned long result = strtoul(value, &end, 0);
    if (errno || end == value || *end || !result || result > limit) return 0;
    return result;
}

static void add_ms(struct timespec *time, unsigned long ms) {
    time->tv_sec += ms / 1000;
    time->tv_nsec += (ms % 1000) * 1000000L;
    if (time->tv_nsec >= 1000000000L) {
        time->tv_sec++;
        time->tv_nsec -= 1000000000L;
    }
}

static double elapsed_ms(const struct timespec *start, const struct timespec *end) {
    return (end->tv_sec - start->tv_sec) * 1000.0 +
           (end->tv_nsec - start->tv_nsec) / 1000000.0;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 4) {
        fprintf(stderr, "usage: %s WINDOW_ID [COUNT=60] [INTERVAL_MS=16]\n", argv[0]);
        return 2;
    }
    unsigned long id = number(argv[1], ~0UL);
    unsigned long count = argc > 2 ? number(argv[2], 10000) : 60;
    unsigned long interval = argc > 3 ? number(argv[3], 1000) : 16;
    if (!id || !count || !interval) {
        fprintf(stderr, "invalid window ID, count, or interval\n");
        return 2;
    }

    Display *display = XOpenDisplay(NULL);
    if (!display) {
        fprintf(stderr, "cannot open X display\n");
        return 1;
    }
    XSetErrorHandler(on_x_error);
    XWindowAttributes attributes;
    if (!XGetWindowAttributes(display, (Window)id, &attributes)) {
        fprintf(stderr, "window %lu does not exist\n", id);
        XCloseDisplay(display);
        return 1;
    }

    struct timespec start, deadline, end, call_start, call_end;
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        perror("clock_gettime");
        XCloseDisplay(display);
        return 1;
    }
    deadline = start;
    double enqueue_ms = 0, max_enqueue_ms = 0;
    for (unsigned long i = 0; i < count; i++) {
        clock_gettime(CLOCK_MONOTONIC, &call_start);
        XMoveWindow(display, (Window)id, i % 2 ? 500 : 80, 530);
        XFlush(display);
        clock_gettime(CLOCK_MONOTONIC, &call_end);
        double duration = elapsed_ms(&call_start, &call_end);
        enqueue_ms += duration;
        if (duration > max_enqueue_ms) max_enqueue_ms = duration;

        add_ms(&deadline, interval);
        int result;
        while ((result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
                                        &deadline, NULL)) == EINTR) {}
        if (result) {
            errno = result;
            perror("clock_nanosleep");
            XCloseDisplay(display);
            return 1;
        }
    }
    XSync(display, False);
    clock_gettime(CLOCK_MONOTONIC, &end);
    printf("moves=%lu elapsed=%.1f ms rate=%.1f/s enqueue_avg=%.3f ms enqueue_max=%.3f ms errors=%d\n",
           count, elapsed_ms(&start, &end), count * 1000.0 / elapsed_ms(&start, &end),
           enqueue_ms / count, max_enqueue_ms, errors);
    XCloseDisplay(display);
    return errors ? 1 : 0;
}

#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t frame_start, last_swap, report_start;
static uint64_t frames, binds, releases;
static uint64_t render_ns, swap_ns, interval_ns, bind_ns, release_ns;
static uint64_t render_max, swap_max, interval_max, bind_max;
static uint64_t egl_frame_start, egl_last_swap, egl_report_start;
static uint64_t egl_frames, egl_submit_ns, egl_swap_ns, egl_interval_ns;
static uint64_t egl_submit_max, egl_swap_max, egl_interval_max;
static uint64_t image_creates, image_destroys, image_create_ns, image_destroy_ns, image_create_max;
static void *image_buffers[64];
static uint64_t image_buffer_hits[64];
static unsigned image_buffer_count;

static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec;
}

static void add(uint64_t *sum, uint64_t *max, uint64_t elapsed) {
    *sum += elapsed;
    if (max && elapsed > *max) *max = elapsed;
}

static void report(uint64_t now) {
    if (!report_start) report_start = now;
    if (now - report_start < 1000000000ull) return;
    if (frames) {
        double seconds = (now - report_start) / 1e9;
        fprintf(stderr,
                "[glx-frame] %.1f swap/s render %.2f/%.2f ms "
                "swap %.2f/%.2f ms interval %.2f/%.2f ms "
                "bind %llu %.2f/%.2f ms release %llu %.2f ms\n",
                frames / seconds, render_ns / (double)frames / 1e6, render_max / 1e6,
                swap_ns / (double)frames / 1e6, swap_max / 1e6,
                interval_ns / (double)frames / 1e6, interval_max / 1e6,
                (unsigned long long)binds, binds ? bind_ns / (double)binds / 1e6 : 0,
                bind_max / 1e6, (unsigned long long)releases,
                releases ? release_ns / (double)releases / 1e6 : 0);
    }
    frames = binds = releases = 0;
    render_ns = swap_ns = interval_ns = bind_ns = release_ns = 0;
    render_max = swap_max = interval_max = bind_max = 0;
    report_start = now;
}

static void egl_report(uint64_t now) {
    if (!egl_report_start) egl_report_start = now;
    if (now - egl_report_start < 1000000000ull) return;
    if (egl_frames) {
        double seconds = (now - egl_report_start) / 1e9;
        fprintf(stderr,
                "[egl-frame] %.1f swap/s submit %.2f/%.2f ms "
                "swap %.2f/%.2f ms interval %.2f/%.2f ms "
                "images create %llu %.2f/%.2f ms destroy %llu %.2f ms\n",
                egl_frames / seconds,
                egl_submit_ns / (double)egl_frames / 1e6, egl_submit_max / 1e6,
                egl_swap_ns / (double)egl_frames / 1e6, egl_swap_max / 1e6,
                egl_interval_ns / (double)egl_frames / 1e6, egl_interval_max / 1e6,
                (unsigned long long)image_creates,
                image_creates ? image_create_ns / (double)image_creates / 1e6 : 0,
                image_create_max / 1e6, (unsigned long long)image_destroys,
                image_destroys ? image_destroy_ns / (double)image_destroys / 1e6 : 0);
        fprintf(stderr, "[egl-images] distinct buffers %u", image_buffer_count);
        for (unsigned i = 0; i < image_buffer_count && i < 16; i++)
            fprintf(stderr, " %p:%llu", image_buffers[i], (unsigned long long)image_buffer_hits[i]);
        fputc('\n', stderr);
    }
    egl_frames = egl_submit_ns = egl_swap_ns = egl_interval_ns = 0;
    egl_submit_max = egl_swap_max = egl_interval_max = 0;
    image_creates = image_destroys = image_create_ns = image_destroy_ns = image_create_max = 0;
    image_buffer_count = 0;
    memset(image_buffers, 0, sizeof(image_buffers));
    memset(image_buffer_hits, 0, sizeof(image_buffer_hits));
    egl_report_start = now;
}

void *eglCreateImageKHR(void *display, void *context, unsigned target,
                        void *buffer, const int *attrs) {
    static void *(*real)(void *, void *, unsigned, void *, const int *);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "eglCreateImageKHR");
    uint64_t start = now_ns();
    void *image = real ? real(display, context, target, buffer, attrs) : NULL;
    pthread_mutex_lock(&lock);
    image_creates++;
    unsigned i = 0;
    for (; i < image_buffer_count && i < 64; i++)
        if (image_buffers[i] == buffer) break;
    if (i < 64) {
        if (i == image_buffer_count) image_buffers[image_buffer_count++] = buffer;
        image_buffer_hits[i]++;
    }
    add(&image_create_ns, &image_create_max, now_ns() - start);
    pthread_mutex_unlock(&lock);
    return image;
}

unsigned eglDestroyImageKHR(void *display, void *image) {
    static unsigned (*real)(void *, void *);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "eglDestroyImageKHR");
    uint64_t start = now_ns();
    unsigned result = real ? real(display, image) : 0;
    pthread_mutex_lock(&lock);
    image_destroys++;
    image_destroy_ns += now_ns() - start;
    pthread_mutex_unlock(&lock);
    return result;
}

unsigned eglMakeCurrent(void *display, void *draw, void *read, void *context) {
    static unsigned (*real)(void *, void *, void *, void *);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "eglMakeCurrent");
    unsigned result = real ? real(display, draw, read, context) : 0;
    if (result && context) {
        pthread_mutex_lock(&lock);
        egl_frame_start = now_ns();
        pthread_mutex_unlock(&lock);
    }
    return result;
}

unsigned eglSwapBuffers(void *display, void *surface) {
    static unsigned (*real)(void *, void *);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "eglSwapBuffers");
    uint64_t start = now_ns();
    unsigned result = real ? real(display, surface) : 0;
    uint64_t end = now_ns();
    pthread_mutex_lock(&lock);
    egl_frames++;
    if (egl_frame_start && start >= egl_frame_start)
        add(&egl_submit_ns, &egl_submit_max, start - egl_frame_start);
    if (egl_last_swap && start >= egl_last_swap)
        add(&egl_interval_ns, &egl_interval_max, start - egl_last_swap);
    add(&egl_swap_ns, &egl_swap_max, end - start);
    egl_last_swap = start;
    egl_report(end);
    pthread_mutex_unlock(&lock);
    return result;
}

void glXWaitX(void) {
    static void (*real)(void);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "glXWaitX");
    if (real) real();
    pthread_mutex_lock(&lock);
    frame_start = now_ns();
    pthread_mutex_unlock(&lock);
}

void glXSwapBuffers(void *display, unsigned long drawable) {
    static void (*real)(void *, unsigned long);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "glXSwapBuffers");
    uint64_t start = now_ns();
    if (real) real(display, drawable);
    uint64_t end = now_ns();
    pthread_mutex_lock(&lock);
    frames++;
    if (frame_start && start >= frame_start)
        add(&render_ns, &render_max, start - frame_start);
    if (last_swap && start >= last_swap)
        add(&interval_ns, &interval_max, start - last_swap);
    add(&swap_ns, &swap_max, end - start);
    last_swap = start;
    report(end);
    pthread_mutex_unlock(&lock);
}

void glXBindTexImageEXT(void *display, unsigned long drawable, int buffer, const int *attrs) {
    static void (*real)(void *, unsigned long, int, const int *);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "glXBindTexImageEXT");
    uint64_t start = now_ns();
    if (real) real(display, drawable, buffer, attrs);
    pthread_mutex_lock(&lock);
    binds++;
    add(&bind_ns, &bind_max, now_ns() - start);
    pthread_mutex_unlock(&lock);
}

void glXReleaseTexImageEXT(void *display, unsigned long drawable, int buffer) {
    static void (*real)(void *, unsigned long, int);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "glXReleaseTexImageEXT");
    uint64_t start = now_ns();
    if (real) real(display, drawable, buffer);
    pthread_mutex_lock(&lock);
    releases++;
    release_ns += now_ns() - start;
    pthread_mutex_unlock(&lock);
}

void *glXGetProcAddress(const unsigned char *name) {
    static void *(*real)(const unsigned char *);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "glXGetProcAddress");
    if (!strcmp((const char *)name, "glXSwapBuffers")) return glXSwapBuffers;
    if (!strcmp((const char *)name, "glXWaitX")) return glXWaitX;
    if (!strcmp((const char *)name, "glXBindTexImageEXT")) return glXBindTexImageEXT;
    if (!strcmp((const char *)name, "glXReleaseTexImageEXT")) return glXReleaseTexImageEXT;
    return real ? real(name) : NULL;
}

void *glXGetProcAddressARB(const unsigned char *name) {
    return glXGetProcAddress(name);
}

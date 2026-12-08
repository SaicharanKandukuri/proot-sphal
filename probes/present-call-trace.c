#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <xcb/present.h>

typedef xcb_void_cookie_t (*present_fn)(xcb_connection_t *, xcb_window_t,
    xcb_pixmap_t, uint32_t, xcb_xfixes_region_t, xcb_xfixes_region_t,
    int16_t, int16_t, xcb_randr_crtc_t, xcb_sync_fence_t, xcb_sync_fence_t,
    uint32_t, uint64_t, uint64_t, uint64_t, uint32_t,
    const xcb_present_notify_t *);

static void trace(xcb_window_t window, xcb_pixmap_t pixmap, uint32_t options) {
    static unsigned calls;
    unsigned n = __sync_add_and_fetch(&calls, 1);
    if (n <= 12 || n % 120 == 0)
        fprintf(stderr, "[present-call] n=%u window=0x%x pixmap=0x%x options=0x%x\n",
            n, window, pixmap, options);
}

#define PRESENT_ARGS xcb_connection_t *c, xcb_window_t window, xcb_pixmap_t pixmap, \
    uint32_t serial, xcb_xfixes_region_t valid, xcb_xfixes_region_t update, \
    int16_t x_off, int16_t y_off, xcb_randr_crtc_t target_crtc, \
    xcb_sync_fence_t wait_fence, xcb_sync_fence_t idle_fence, uint32_t options, \
    uint64_t target_msc, uint64_t divisor, uint64_t remainder, uint32_t notifies_len, \
    const xcb_present_notify_t *notifies
#define PRESENT_VALUES c, window, pixmap, serial, valid, update, x_off, y_off, \
    target_crtc, wait_fence, idle_fence, options, target_msc, divisor, remainder, \
    notifies_len, notifies

xcb_void_cookie_t xcb_present_pixmap(PRESENT_ARGS) {
    static present_fn next;
    if (!next) next = (present_fn)dlsym(RTLD_NEXT, "xcb_present_pixmap");
    trace(window, pixmap, options);
    return next(PRESENT_VALUES);
}

xcb_void_cookie_t xcb_present_pixmap_checked(PRESENT_ARGS) {
    static present_fn next;
    if (!next) next = (present_fn)dlsym(RTLD_NEXT, "xcb_present_pixmap_checked");
    trace(window, pixmap, options);
    return next(PRESENT_VALUES);
}

#include <android/hardware_buffer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <unistd.h>
#include <xcb/composite.h>
#include <xcb/dri3.h>
#include <xcb/xcb.h>
#include <xcb/xcbext.h>

typedef struct {
    uint8_t major, minor;
    uint16_t length;
    uint32_t pixmap;
} ahb_request;

static void check(xcb_connection_t *c, xcb_void_cookie_t cookie, const char *step) {
    xcb_generic_error_t *error = xcb_request_check(c, cookie);
    if (error) {
        fprintf(stderr, "%s: X error %u (major %u minor %u resource 0x%x)\n", step,
                error->error_code, error->major_code, error->minor_code, error->resource_id);
        exit(1);
    }
}

int main(int argc, char **argv) {
    if (argc > 2) return 2;
    xcb_connection_t *c = xcb_connect(NULL, NULL);
    if (xcb_connection_has_error(c)) return 1;
    xcb_screen_t *s = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    xcb_window_t w = xcb_generate_id(c);
#ifdef ARGB_TEST
    xcb_visualid_t visual = XCB_NONE;
    for (xcb_depth_iterator_t d = xcb_screen_allowed_depths_iterator(s); d.rem; xcb_depth_next(&d)) {
        if (d.data->depth != 32) continue;
        for (xcb_visualtype_iterator_t v = xcb_depth_visuals_iterator(d.data); v.rem; xcb_visualtype_next(&v)) {
            if (v.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR) { visual = v.data->visual_id; break; }
        }
        if (visual) break;
    }
    if (!visual) { fputs("No 32-bit TrueColor visual\n", stderr); return 2; }
    xcb_colormap_t colormap = xcb_generate_id(c);
    check(c, xcb_create_colormap_checked(c, XCB_COLORMAP_ALLOC_NONE, colormap, s->root, visual), "create colormap");
    fprintf(stderr, "32-bit visual=0x%x colormap=0x%x root=0x%x\n", visual, colormap, s->root);
    uint32_t values[] = {0, 0, colormap};
    check(c, xcb_create_window_checked(c, 32, w, s->root, 0, 0, 64, 64,
          0, XCB_WINDOW_CLASS_INPUT_OUTPUT, visual,
          XCB_CW_BACK_PIXEL | XCB_CW_BORDER_PIXEL | XCB_CW_COLORMAP, values), "create window");
#else
    uint32_t values[] = { s->white_pixel };
    check(c, xcb_create_window_checked(c, s->root_depth, w, s->root, 0, 0, 64, 64,
          0, XCB_WINDOW_CLASS_INPUT_OUTPUT, s->root_visual, XCB_CW_BACK_PIXEL, values), "create window");
#endif
    check(c, xcb_composite_redirect_window_checked(c, w, XCB_COMPOSITE_REDIRECT_MANUAL), "redirect");
    check(c, xcb_map_window_checked(c, w), "map");
    xcb_pixmap_t p = xcb_generate_id(c);
    check(c, xcb_composite_name_window_pixmap_checked(c, w, p), "name pixmap");
    xcb_gcontext_t gc = xcb_generate_id(c);
    uint32_t color[] = {
#ifdef ARGB_TEST
        0x80402010
#else
        0x123456
#endif
    };
    check(c, xcb_create_gc_checked(c, gc, w, XCB_GC_FOREGROUND, color), "create gc");
    xcb_rectangle_t rect = {0, 0, 64, 64};
    check(c, xcb_poly_fill_rectangle_checked(c, w, gc, 1, &rect), "paint");

    int sv[2] = {-1, -1};
    if (argc == 2) {
        struct sockaddr_un address = {.sun_family = AF_UNIX};
        if (strlen(argv[1]) >= sizeof(address.sun_path)) return 2;
        memcpy(address.sun_path, argv[1], strlen(argv[1]) + 1);
        sv[0] = socket(AF_UNIX, SOCK_STREAM, 0);
        if (sv[0] < 0 || connect(sv[0], (struct sockaddr *)&address, sizeof(address))) return 2;
    } else if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) return 2;
    ahb_request out = {.pixmap = p};
    struct iovec parts[4] = {{0}, {0}, {&out, sizeof(out)}, {NULL, 0}};
    static const xcb_protocol_request_t req = {.count = 2, .ext = &xcb_dri3_id,
        .opcode = 200, .isvoid = 1};
    int transfer_fd = dup(sv[0]);
    if (transfer_fd < 0) return 2;
    xcb_void_cookie_t cookie = {.sequence = xcb_send_request_with_fds(c,
        XCB_REQUEST_CHECKED, parts + 2, &req, 1, &transfer_fd)};
    xcb_flush(c);
    check(c, cookie, "export redirected pixmap");
    if (argc == 2) {
        printf("exported redirected pixmap 0x%x to %s\n", p, argv[1]);
        char signal;
        ssize_t n = read(sv[0], &signal, 1);
        if (n != 1 || signal != 'A') {
            fprintf(stderr, "guest first-frame ack failed: read=%zd signal=%d\n", n,
                    n == 1 ? signal : -1);
            return 3;
        }
        color[0] =
#ifdef ARGB_TEST
            0x40a0b0c0;
#else
            0xa0b0c0;
#endif
        check(c, xcb_change_gc_checked(c, gc, XCB_GC_FOREGROUND, color), "change color");
        check(c, xcb_poly_fill_rectangle_checked(c, w, gc, 1, &rect), "repaint");
        if (write(sv[0], "U", 1) != 1 ||
            read(sv[0], &signal, 1) != 1 || signal != 'P') return 4;
        puts("repaint observed by guest");
        close(sv[0]);
        xcb_disconnect(c);
        return 0;
    }
    AHardwareBuffer *buffer = NULL;
    if (AHardwareBuffer_recvHandleFromUnixSocket(sv[1], &buffer) || !buffer) return 3;
    AHardwareBuffer_Desc desc;
    AHardwareBuffer_describe(buffer, &desc);
    printf("redirected pixmap AHB: %ux%u format %u stride %u usage %llu\n",
        desc.width, desc.height, desc.format, desc.stride, (unsigned long long) desc.usage);
    void *data = NULL;
    if (AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, NULL, &data)) return 4;
    printf("first pixel BGRA-like bytes: %02x %02x %02x %02x\n",
        ((unsigned char *)data)[0], ((unsigned char *)data)[1],
        ((unsigned char *)data)[2], ((unsigned char *)data)[3]);
    AHardwareBuffer_unlock(buffer, NULL);
    AHardwareBuffer_release(buffer);
    close(sv[0]); close(sv[1]);
    xcb_disconnect(c);
    return 0;
}

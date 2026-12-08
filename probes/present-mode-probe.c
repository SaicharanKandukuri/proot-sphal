#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <xcb/composite.h>
#include <xcb/present.h>
#include <xcb/xcb.h>

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static unsigned watch_tree(xcb_connection_t *conn, xcb_window_t window) {
    unsigned watched = 0;
    xcb_query_tree_reply_t *tree = xcb_query_tree_reply(conn, xcb_query_tree(conn, window), NULL);
    if (!tree) return 0;
    xcb_window_t *children = xcb_query_tree_children(tree);
    int count = xcb_query_tree_children_length(tree);
    for (int i = 0; i < count; i++) {
        xcb_present_event_t id = xcb_generate_id(conn);
        xcb_void_cookie_t selected = xcb_present_select_input_checked(
            conn, id, children[i], XCB_PRESENT_EVENT_MASK_COMPLETE_NOTIFY | XCB_PRESENT_EVENT_MASK_IDLE_NOTIFY);
        xcb_generic_error_t *error = xcb_request_check(conn, selected);
        if (!error) watched++;
        free(error);
        watched += watch_tree(conn, children[i]);
    }
    free(tree);
    return watched;
}

int main(int argc, char **argv) {
    int screen_index;
    xcb_connection_t *conn = xcb_connect(NULL, &screen_index);
    if (!conn || xcb_connection_has_error(conn)) {
        fprintf(stderr, "Cannot connect to X11\n");
        return 1;
    }

    const xcb_query_extension_reply_t *ext = xcb_get_extension_data(conn, &xcb_present_id);
    if (!ext || !ext->present) {
        fprintf(stderr, "X Present is unavailable\n");
        xcb_disconnect(conn);
        return 1;
    }

    xcb_screen_iterator_t screens = xcb_setup_roots_iterator(xcb_get_setup(conn));
    while (screen_index-- > 0) xcb_screen_next(&screens);
    int all = argc > 1 && argv[1][0] == 'a' && argv[1][1] == 'l' && argv[1][2] == 'l' && !argv[1][3];
    xcb_window_t window = argc > 1 && !all ? (xcb_window_t)strtoul(argv[1], NULL, 0) : screens.data->root;
    int seconds = argc > 2 ? atoi(argv[2]) : 8;
    if (!window || seconds < 1 || seconds > 60) {
        fprintf(stderr, "Usage: %s [window-xid|all] [seconds: 1..60]\n", argv[0]);
        xcb_disconnect(conn);
        return 2;
    }

    xcb_present_event_t event_id = xcb_generate_id(conn);
    xcb_void_cookie_t selected = xcb_present_select_input_checked(
        conn, event_id, window, XCB_PRESENT_EVENT_MASK_COMPLETE_NOTIFY | XCB_PRESENT_EVENT_MASK_IDLE_NOTIFY);
    xcb_generic_error_t *error = xcb_request_check(conn, selected);
    if (error) {
        fprintf(stderr, "Present event selection failed: X error %u\n", error->error_code);
        free(error);
        xcb_disconnect(conn);
        return 1;
    }
    unsigned watched = all ? watch_tree(conn, window) + 1 : 1;
    xcb_composite_get_overlay_window_reply_t *overlay = NULL;
    if (all) {
        overlay = xcb_composite_get_overlay_window_reply(conn,
            xcb_composite_get_overlay_window(conn, window), NULL);
        if (overlay && overlay->overlay_win) {
            fprintf(stderr, "Composite overlay window=0x%x\n", overlay->overlay_win);
            xcb_present_event_t id = xcb_generate_id(conn);
            xcb_void_cookie_t selected = xcb_present_select_input_checked(
                conn, id, overlay->overlay_win, XCB_PRESENT_EVENT_MASK_COMPLETE_NOTIFY | XCB_PRESENT_EVENT_MASK_IDLE_NOTIFY);
            xcb_generic_error_t *overlay_error = xcb_request_check(conn, selected);
            if (!overlay_error) watched++;
            free(overlay_error);
        }
    }
    fprintf(stderr, "Watching %u Present windows\n", watched);

    unsigned counts[4] = {0}, idle_count = 0;
    int64_t end = now_ms() + seconds * 1000;
    while (now_ms() < end) {
        struct pollfd fd = { .fd = xcb_get_file_descriptor(conn), .events = POLLIN };
        int remaining = (int)(end - now_ms());
        if (remaining > 0) poll(&fd, 1, remaining);
        xcb_generic_event_t *event;
        while ((event = xcb_poll_for_event(conn))) {
            if ((event->response_type & 0x7f) == XCB_GE_GENERIC) {
                xcb_present_complete_notify_event_t *present = (void *)event;
                if (present->extension == ext->major_opcode &&
                    present->event_type == XCB_PRESENT_IDLE_NOTIFY) {
                    xcb_present_idle_notify_event_t *idle = (void *)event;
                    idle_count++;
                    if (idle_count <= 20)
                        fprintf(stderr, "Idle window=0x%x pixmap=0x%x serial=%u\n",
                                idle->window, idle->pixmap, idle->serial);
                } else if (present->extension == ext->major_opcode &&
                    present->event_type == XCB_PRESENT_COMPLETE_NOTIFY && present->mode < 4) {
                    counts[present->mode]++;
                    if (counts[0] + counts[1] + counts[2] + counts[3] <= 20)
                        fprintf(stderr, "Present window=0x%x kind=%u mode=%u serial=%u\n",
                                present->window, present->kind, present->mode, present->serial);
                }
            }
            free(event);
        }
    }

    printf("window=0x%x watched=%u copy=%u flip=%u skip=%u suboptimal-copy=%u idle=%u\n",
           window, watched, counts[0], counts[1], counts[2], counts[3], idle_count);
    xcb_disconnect(conn);
    free(overlay);
    return counts[0] + counts[1] + counts[2] + counts[3] ? 0 : 3;
}

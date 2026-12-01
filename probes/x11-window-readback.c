#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Keep this probe buildable with the XComposite runtime library alone. */
extern Pixmap XCompositeNameWindowPixmap(Display *, Window);

int main(int argc, char **argv) {
    if (argc != 2 && (argc != 3 || strcmp(argv[2], "--named-pixmap")) && argc != 4) {
        fprintf(stderr, "usage: %s WINDOW_ID [--named-pixmap | X Y]\n", argv[0]);
        return 2;
    }
    char *end;
    unsigned long id = strtoul(argv[1], &end, 0);
    if (!id || *end) return 2;
    Display *display = XOpenDisplay(NULL);
    if (!display) return 1;
    XWindowAttributes attr;
    if (!XGetWindowAttributes(display, (Window)id, &attr) ||
        attr.width <= 0 || attr.height <= 0) return 1;
    XSync(display, False);
    Pixmap pixmap = argc == 3 ? XCompositeNameWindowPixmap(display, (Window)id) : None;
    if (argc == 3 && pixmap == None) return 1;
    XImage *image = XGetImage(display, pixmap == None ? (Drawable)id : pixmap, 0, 0,
                              (unsigned)attr.width, (unsigned)attr.height,
                              AllPlanes, ZPixmap);
    if (!image) return 1;
    uint64_t nonzero = 0, samples = 0;
    unsigned long center = XGetPixel(image, attr.width / 2, attr.height / 2);
    for (int y = 0; y < attr.height; y += 16) {
        for (int x = 0; x < attr.width; x += 16) {
            if (XGetPixel(image, x, y) & 0x00ffffffUL) nonzero++;
            samples++;
        }
    }
    printf("window=0x%lx pixmap=0x%lx size=%dx%d depth=%d title=0x%08lx center=0x%08lx nonblack=%" PRIu64 "/%" PRIu64 "\n",
           id, pixmap, attr.width, attr.height, attr.depth,
           XGetPixel(image, attr.width / 2, attr.height > 12 ? 12 : 0), center, nonzero, samples);
    if (argc == 4) {
        char *xend, *yend;
        long x = strtol(argv[2], &xend, 0), y = strtol(argv[3], &yend, 0);
        if (*xend || *yend || x < 0 || y < 0 || x >= attr.width || y >= attr.height) return 2;
        printf("sample=(%ld,%ld) pixel=0x%08lx\n", x, y, XGetPixel(image, (int)x, (int)y));
    }
    XDestroyImage(image);
    if (pixmap != None) XFreePixmap(display, pixmap);
    XCloseDisplay(display);
    return 0;
}

#include <dlfcn.h>
#include <stdio.h>

extern void *hybris_dlopen(const char *filename, int flag);
extern void *hybris_dlsym(void *handle, const char *symbol);
extern char *hybris_dlerror(void);

static int probe(const char *library, const char *const *symbols, size_t count)
{
    void *handle = hybris_dlopen(library, RTLD_NOW | RTLD_LOCAL);
    int missing = 0;
    size_t i;

    if (handle == NULL) {
        const char *error = hybris_dlerror();
        fprintf(stderr, "OPEN=MISSING library=%s error=%s\n", library,
                error ? error : "(no loader detail)");
        return 1;
    }
    printf("OPEN=AVAILABLE library=%s\n", library);
    for (i = 0; i < count; ++i) {
        if (hybris_dlsym(handle, symbols[i]) != NULL)
            printf("SYMBOL=AVAILABLE library=%s name=%s\n", library,
                   symbols[i]);
        else {
            const char *error = hybris_dlerror();
            printf("SYMBOL=MISSING library=%s name=%s error=%s\n", library,
                   symbols[i], error ? error : "(no loader detail)");
            missing = 1;
        }
    }
    return missing;
}

int main(void)
{
    static const char *const nativewindow_symbols[] = {
        "AHardwareBuffer_recvHandleFromUnixSocket",
        "AHardwareBuffer_sendHandleToUnixSocket",
    };
    static const char *const egl_symbols[] = {
        "eglGetNativeClientBufferANDROID",
    };
    int missing = probe("/system/lib64/libnativewindow.so",
                        nativewindow_symbols,
                        sizeof(nativewindow_symbols) /
                            sizeof(nativewindow_symbols[0]));

    missing |= probe("/system/lib64/libEGL.so", egl_symbols,
                     sizeof(egl_symbols) / sizeof(egl_symbols[0]));
    /* hybris_dlclose aborts while unregistering TLS; process exit reclaims it. */
    return missing;
}

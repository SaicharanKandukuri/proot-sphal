#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Run only with the experimental libdrm_ahb artifact in LD_PRELOAD. */
typedef int (*drm_open_fn)(const char*, const char*);
typedef int (*drm_node_type_fn)(int);

static int fail(const char* what) {
    fprintf(stderr, "FAIL %s: errno=%d (%s)\n", what, errno, strerror(errno));
    return 1;
}

int main(void) {
    void* fcntl_sym = dlsym(RTLD_DEFAULT, "fcntl");
    Dl_info info;
    if (!fcntl_sym || !dladdr(fcntl_sym, &info) || !info.dli_fname)
        return fail("resolve libc fcntl");
    if (strstr(info.dli_fname, "libdrm")) {
        fprintf(stderr, "FAIL fcntl still interposed by %s\n", info.dli_fname);
        return 1;
    }

    char path[] = "/tmp/drm-fcntl-contract.XXXXXX";
    int ordinary = mkstemp(path);
    if (ordinary < 0) return fail("mkstemp");
    unlink(path);
    if (fcntl(ordinary, F_SETFD, FD_CLOEXEC) ||
        !(fcntl(ordinary, F_GETFD) & FD_CLOEXEC))
        return fail("ordinary fd flags");

    struct flock lock = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
    if (fcntl(ordinary, F_GETLK, &lock)) return fail("ordinary F_GETLK");
    int ordinary_dup = fcntl(ordinary, F_DUPFD_CLOEXEC, 0);
    if (ordinary_dup < 0 || !(fcntl(ordinary_dup, F_GETFD) & FD_CLOEXEC))
        return fail("ordinary F_DUPFD_CLOEXEC");
    close(ordinary_dup);
    close(ordinary);

    drm_open_fn drm_open = (drm_open_fn)dlsym(RTLD_DEFAULT, "drmOpen");
    drm_node_type_fn node_type =
        (drm_node_type_fn)dlsym(RTLD_DEFAULT, "drmGetNodeTypeFromFd");
    if (!drm_open || !node_type) return fail("resolve experimental DRM API");

    int fake = drm_open(NULL, NULL);
    if (fake < 0 || node_type(fake) < 0) return fail("open tracked fake fd");
    if (fcntl(fake, F_SETFD, FD_CLOEXEC) || node_type(fake) < 0)
        return fail("fake fd libc fcntl flags");

    int explicit_dup = dup(fake);
    if (explicit_dup < 0 || node_type(explicit_dup) < 0)
        return fail("tracked dup");

    int fcntl_dup = fcntl(fake, F_DUPFD_CLOEXEC, 0);
    if (fcntl_dup < 0) return fail("untracked F_DUPFD_CLOEXEC");
    if (node_type(fcntl_dup) >= 0) {
        fprintf(stderr, "FAIL fcntl duplicate unexpectedly tracked\n");
        return 1;
    }
    if (node_type(fake) < 0) return fail("original fake fd after F_DUPFD");

    close(fcntl_dup);
    close(explicit_dup);
    int old_fake = fake;
    close(fake);
    int reused = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (reused < 0) return fail("open reuse control");
    if (reused == old_fake && node_type(reused) >= 0) {
        fprintf(stderr, "FAIL reused ordinary fd retained fake identity\n");
        return 1;
    }
    close(reused);

    printf("DRM_FCNTL_CONTRACT_OK fcntl=%s\n", info.dli_fname);
    return 0;
}

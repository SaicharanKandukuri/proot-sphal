#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <xf86drm.h>

#ifndef CLOSE_RANGE_CLOEXEC
#define CLOSE_RANGE_CLOEXEC (1U << 2)
#endif
#ifndef CLOSE_RANGE_UNSHARE
#define CLOSE_RANGE_UNSHARE (1U << 1)
#endif

#define MAX_SCAN_FD 1024
#define MAX_FAKE_FDS 64

extern int close_range(unsigned int first, unsigned int last, int flags);

static int failures;

#define CHECK(cond, fmt, ...) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL:%d: " fmt " (errno=%d %s)\n", __LINE__, \
                ##__VA_ARGS__, errno, strerror(errno)); \
        failures++; \
    } \
} while (0)

static int fdinfo_id(int fd, uint64_t* out) {
    char path[64], buf[1024];
    snprintf(path, sizeof path, "/proc/self/fdinfo/%d", fd);
    int pfd = open(path, O_RDONLY | O_CLOEXEC);
    if (pfd < 0) return 0;
    ssize_t n = read(pfd, buf, sizeof buf - 1);
    int saved = errno;
    close(pfd);
    errno = saved;
    if (n <= 0) return 0;
    buf[n] = 0;
    char* s = strstr(buf, "eventfd-id:");
    if (!s) return 0;
    s += strlen("eventfd-id:");
    while (*s == ' ' || *s == '\t') s++;
    char* end = NULL;
    errno = 0;
    unsigned long long value = strtoull(s, &end, 10);
    if (errno || end == s) return 0;
    *out = (uint64_t)value;
    return 1;
}

static int find_same_id(int public_fd, uint64_t id) {
    for (int fd = 0; fd < MAX_SCAN_FD; fd++) {
        if (fd == public_fd) continue;
        uint64_t candidate = 0;
        if (fdinfo_id(fd, &candidate) && candidate == id) return fd;
    }
    errno = ENOENT;
    return -1;
}

static int fake_open(void) {
    return open("/dev/dri/card9", O_RDWR | O_CLOEXEC);
}

static int is_fake(int fd) {
    return drmGetNodeTypeFromFd(fd) == DRM_NODE_PRIMARY;
}

static void test_fd_zero(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open for fd-zero test");
    if (fake < 0) return;
    (void)syscall(SYS_close, 0);
    int r = dup2(fake, 0);
    CHECK(r == 0, "dup2 fake onto fd 0 returned %d", r);
    CHECK(is_fake(0), "fd 0 was not classified as fake");
    close(0);
    close(fake);
}

static void test_dup_and_guard(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open for dup/guard test");
    if (fake < 0) return;

    uint64_t id1 = 0, id2 = 0, id3 = 0;
    CHECK(fdinfo_id(fake, &id1), "public fd has no eventfd-id");
    int guard = find_same_id(fake, id1);
    CHECK(guard >= 0, "guard with matching eventfd-id not found");
    CHECK(guard >= 0 && fdinfo_id(guard, &id2) && fdinfo_id(guard, &id3) &&
          id1 == id2 && id2 == id3,
          "guard eventfd-id was not stable");

    int alias = dup(fake);
    CHECK(alias >= 0, "dup fake fd");
    CHECK(alias >= 0 && is_fake(alias), "dup alias was not tracked");

    int untracked = fcntl(fake, F_DUPFD_CLOEXEC, 100);
    CHECK(untracked >= 0, "F_DUPFD_CLOEXEC fake fd");
    CHECK(untracked >= 0 && !is_fake(untracked), "F_DUPFD_CLOEXEC alias was tracked");

    if (untracked >= 0) close(untracked);
    if (alias >= 0) close(alias);
    close(fake);
}

static void test_raw_close_no_reuse(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open for raw-close/no-reuse test");
    if (fake < 0) return;
    uint64_t old_id = 0;
    CHECK(fdinfo_id(fake, &old_id), "raw-close/no-reuse public id");
    int guard = find_same_id(fake, old_id);
    CHECK(guard >= 0, "raw-close/no-reuse guard");

    CHECK(syscall(SYS_close, fake) == 0, "raw close public fd without reuse");
    errno = 0;
    CHECK(!is_fake(fake) && errno == EBADF,
          "closed raw fd did not fail classification with EBADF");
    CHECK(guard < 0 || fcntl(guard, F_GETFD) < 0,
          "definitively closed fd left its guard open");
}

static void test_raw_close_reuse_devnull(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open for raw-close/devnull test");
    if (fake < 0) return;
    uint64_t old_id = 0;
    CHECK(fdinfo_id(fake, &old_id), "raw-close/devnull public id");
    int guard = find_same_id(fake, old_id);
    CHECK(guard >= 0, "raw-close/devnull guard");

    CHECK(syscall(SYS_close, fake) == 0, "raw close before /dev/null reuse");
    int replacement = open("/dev/null", O_RDONLY | O_CLOEXEC);
    CHECK(replacement >= 0, "open /dev/null replacement");
    if (replacement < 0) return;
    if (replacement != fake) {
        CHECK(syscall(SYS_dup3, replacement, fake, O_CLOEXEC) == fake,
              "raw dup3 /dev/null onto reused number");
        close(replacement);
        replacement = fake;
    }
    CHECK(!is_fake(replacement), "/dev/null reuse retained fake classification");
    CHECK(fcntl(replacement, F_GETFD) >= 0, "classification closed /dev/null replacement");
    CHECK(guard < 0 || fcntl(guard, F_GETFD) < 0,
          "/dev/null reuse left stale guard open");
    close(replacement);
}

static void test_raw_close_reuse_eventfd(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open for raw-close/eventfd test");
    if (fake < 0) return;
    uint64_t old_id = 0, guard_id = 0;
    CHECK(fdinfo_id(fake, &old_id), "raw-close public id");
    int guard = find_same_id(fake, old_id);
    CHECK(guard >= 0 && fdinfo_id(guard, &guard_id) && guard_id == old_id,
          "raw-close guard id");

    CHECK(syscall(SYS_close, fake) == 0, "raw close public fd");
    int replacement = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    CHECK(replacement >= 0, "replacement eventfd");
    if (replacement < 0) return;
    if (replacement != fake) {
        CHECK(syscall(SYS_dup3, replacement, fake, O_CLOEXEC) == fake,
              "raw dup3 replacement onto reused number");
        syscall(SYS_close, replacement);
        replacement = fake;
    }
    uint64_t replacement_id = 0;
    CHECK(fdinfo_id(replacement, &replacement_id), "replacement id");
    CHECK(replacement_id != old_id, "live guard did not prevent eventfd-id reuse");
    CHECK(!is_fake(replacement), "raw-reused fd retained fake classification");
    CHECK(guard < 0 || fcntl(guard, F_GETFD) < 0,
          "same-generation stale guard remained open");
    close(replacement);
}

static void test_close_range(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open for close_range test");
    if (fake < 0) return;
    uint64_t id = 0;
    CHECK(fdinfo_id(fake, &id), "close_range public id");
    int guard = find_same_id(fake, id);
    CHECK(guard >= 0, "close_range guard not found");
    CHECK(close_range((unsigned)fake, (unsigned)fake, 0) == 0,
          "libc close_range(public, public)");
    CHECK(fcntl(fake, F_GETFD) < 0, "close_range left public open");
    CHECK(guard < 0 || fcntl(guard, F_GETFD) < 0,
          "close_range left paired guard open");

    fake = fake_open();
    CHECK(fake >= 0, "open for guard close_range test");
    if (fake < 0) return;
    CHECK(fdinfo_id(fake, &id), "guard close_range public id");
    guard = find_same_id(fake, id);
    CHECK(guard >= 0, "guard close_range peer not found");
    if (guard >= 0)
        CHECK(close_range((unsigned)guard, (unsigned)guard, 0) == 0,
              "libc close_range(guard, guard)");
    CHECK(fcntl(fake, F_GETFD) < 0,
          "close_range of guard left paired public open");

    fake = fake_open();
    CHECK(fake >= 0, "open for close_range CLOEXEC test");
    if (fake < 0) return;
    CHECK(close_range((unsigned)fake, (unsigned)fake, CLOSE_RANGE_CLOEXEC) == 0,
          "close_range CLOEXEC");
    CHECK(is_fake(fake), "close_range CLOEXEC purged fake record");
    CHECK((fcntl(fake, F_GETFD) & FD_CLOEXEC) != 0,
          "close_range CLOEXEC did not set FD_CLOEXEC");
    close(fake);

    fake = fake_open();
    CHECK(fake >= 0, "open for invalid close_range test");
    if (fake < 0) return;
    errno = 0;
    CHECK(close_range((unsigned)fake + 1, (unsigned)fake, 0) < 0 && errno == EINVAL,
          "invalid close_range did not return EINVAL");
    CHECK(is_fake(fake), "invalid close_range mutated fake record");
    errno = 0;
    CHECK(close_range((unsigned)fake, (unsigned)fake, CLOSE_RANGE_UNSHARE) < 0 &&
          errno == EOPNOTSUPP, "close_range UNSHARE fake range was not rejected");
    CHECK(is_fake(fake), "rejected close_range UNSHARE mutated fake record");
    errno = 0;
    CHECK(close_range(0x7fffffffu, 0x7fffffffu, CLOSE_RANGE_UNSHARE) < 0 &&
          errno == EOPNOTSUPP, "close_range UNSHARE missed range with live fake registry");
    CHECK(is_fake(fake), "missed-range UNSHARE mutated fake record");
    errno = 0;
    CHECK(close_range(0x7fffffffu, 0x7fffffffu,
                      CLOSE_RANGE_UNSHARE | CLOSE_RANGE_CLOEXEC) < 0 &&
          errno == EOPNOTSUPP, "combined UNSHARE|CLOEXEC was not rejected");
    CHECK(is_fake(fake), "combined UNSHARE|CLOEXEC mutated fake record");
    close(fake);
    errno = 0;
    CHECK(close_range(0x7fffffffu, 0x7fffffffu, CLOSE_RANGE_UNSHARE) < 0 &&
          errno == EOPNOTSUPP, "UNSHARE was not rejected with empty registry");
    errno = 0;
    CHECK(close_range(0x7fffffffu, 0x7fffffffu,
                      CLOSE_RANGE_UNSHARE | CLOSE_RANGE_CLOEXEC) < 0 &&
          errno == EOPNOTSUPP,
          "combined UNSHARE|CLOEXEC was not rejected with empty registry");
}

static void test_normal_dup2_over_fake(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open fake target for normal dup2");
    if (fake < 0) return;
    uint64_t fake_id = 0;
    CHECK(fdinfo_id(fake, &fake_id), "normal dup2 fake id");
    int guard = find_same_id(fake, fake_id);
    CHECK(guard >= 0, "normal dup2 guard not found");

    int normal = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    CHECK(normal >= 0, "normal eventfd source");
    if (normal < 0) { close(fake); return; }
    uint64_t normal_id = 0, target_id = 0;
    CHECK(fdinfo_id(normal, &normal_id), "normal source id");
    CHECK(dup2(normal, fake) == fake, "normal dup2 overwrite fake target");
    CHECK(!is_fake(fake), "normal dup2 target remained fake");
    CHECK(fdinfo_id(fake, &target_id) && target_id == normal_id,
          "normal dup2 target identity mismatch");
    CHECK(guard < 0 || fcntl(guard, F_GETFD) < 0,
          "normal dup2 left old fake guard open");
    close(fake);
    close(normal);
}

typedef struct {
    int target;
    atomic_int start;
    atomic_int replaced;
    atomic_int stop;
    atomic_int after_replace_fake;
    atomic_uint scans;
} dup2_race_t;

static void* classify_during_dup2(void* arg) {
    dup2_race_t* race = arg;
    while (!atomic_load_explicit(&race->start, memory_order_acquire)) { }
    while (!atomic_load_explicit(&race->stop, memory_order_acquire)) {
        int started_after_replace =
            atomic_load_explicit(&race->replaced, memory_order_acquire);
        int fake = is_fake(race->target);
        if (started_after_replace && fake)
            atomic_store_explicit(&race->after_replace_fake, 1, memory_order_release);
        atomic_fetch_add_explicit(&race->scans, 1, memory_order_release);
    }
    return NULL;
}

static void test_normal_dup2_race(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open fake target for dup2 race");
    if (fake < 0) return;
    int normal = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    CHECK(normal >= 0, "normal source for dup2 race");
    if (normal < 0) { close(fake); return; }

    dup2_race_t race = { .target = fake };
    pthread_t thread;
    int err = pthread_create(&thread, NULL, classify_during_dup2, &race);
    CHECK(err == 0, "pthread_create for dup2 race returned %d", err);
    if (err) { close(normal); close(fake); return; }

    atomic_store_explicit(&race.start, 1, memory_order_release);
    while (atomic_load_explicit(&race.scans, memory_order_acquire) < 32) { }
    CHECK(dup2(normal, fake) == fake, "normal-source dup2 during classifier race");
    atomic_store_explicit(&race.replaced, 1, memory_order_release);
    unsigned int baseline = atomic_load_explicit(&race.scans, memory_order_acquire);
    while (atomic_load_explicit(&race.scans, memory_order_acquire) < baseline + 128) { }
    atomic_store_explicit(&race.stop, 1, memory_order_release);
    CHECK(pthread_join(thread, NULL) == 0, "pthread_join for dup2 race");
    CHECK(!atomic_load_explicit(&race.after_replace_fake, memory_order_acquire),
          "classifier observed fake identity after normal dup2 completed");
    CHECK(!is_fake(fake), "dup2 race target remained fake after replacement");
    close(fake);
    close(normal);
}

typedef struct {
    int target;
    atomic_int start;
    atomic_int stop;
    atomic_uint scans;
} tracked_replace_race_t;

static void* classify_during_tracked_replace(void* arg) {
    tracked_replace_race_t* race = arg;
    while (!atomic_load_explicit(&race->start, memory_order_acquire)) { }
    while (!atomic_load_explicit(&race->stop, memory_order_acquire)) {
        (void)is_fake(race->target);
        atomic_fetch_add_explicit(&race->scans, 1, memory_order_release);
    }
    return NULL;
}

static void test_tracked_alias_replacement_race(void) {
    int source_a = fake_open();
    int source_b = fake_open();
    CHECK(source_a >= 0 && source_b >= 0, "open sources for tracked replacement race");
    if (source_a < 0 || source_b < 0) {
        if (source_a >= 0) close(source_a);
        if (source_b >= 0) close(source_b);
        return;
    }
    int target = dup(source_a);
    CHECK(target >= 0 && is_fake(target), "create tracked replacement target");
    if (target < 0) { close(source_b); close(source_a); return; }

    tracked_replace_race_t race = { .target = target };
    pthread_t thread;
    int err = pthread_create(&thread, NULL, classify_during_tracked_replace, &race);
    CHECK(err == 0, "pthread_create for tracked replacement race returned %d", err);
    if (err) { close(target); close(source_b); close(source_a); return; }

    atomic_store_explicit(&race.start, 1, memory_order_release);
    while (atomic_load_explicit(&race.scans, memory_order_acquire) < 32) { }
    for (int i = 0; i < 256; i++) {
        int source = (i & 1) ? source_b : source_a;
        if (dup2(source, target) != target || !is_fake(target)) {
            CHECK(0, "tracked alias replacement lost registry entry at iteration %d", i);
            break;
        }
    }
    atomic_store_explicit(&race.stop, 1, memory_order_release);
    CHECK(pthread_join(thread, NULL) == 0, "pthread_join for tracked replacement race");
    uint64_t target_id = 0, expected_id = 0;
    CHECK(fdinfo_id(target, &target_id) && fdinfo_id(source_b, &expected_id) &&
          target_id == expected_id, "tracked replacement target identity mismatch");
    CHECK(is_fake(target), "tracked replacement target ended untracked");
    close(target);
    close(source_b);
    close(source_a);
}

typedef struct {
    int source_a;
    int source_b;
    int mutating_source;
    atomic_int start;
    atomic_int stop;
    atomic_uint mutations;
    atomic_int failed;
} mutating_source_race_t;

static void* mutate_tracked_source(void* arg) {
    mutating_source_race_t* race = arg;
    unsigned int iteration = 0;
    while (!atomic_load_explicit(&race->start, memory_order_acquire)) { }
    while (!atomic_load_explicit(&race->stop, memory_order_acquire)) {
        int source = (iteration++ & 1) ? race->source_b : race->source_a;
        if (dup2(source, race->mutating_source) != race->mutating_source) {
            atomic_store_explicit(&race->failed, 1, memory_order_release);
            break;
        }
        atomic_fetch_add_explicit(&race->mutations, 1, memory_order_release);
    }
    return NULL;
}

static void test_mutating_source_alias(void) {
    int source_a = fake_open();
    int source_b = fake_open();
    CHECK(source_a >= 0 && source_b >= 0, "open fake mutating-source roots");
    if (source_a < 0 || source_b < 0) {
        if (source_a >= 0) close(source_a);
        if (source_b >= 0) close(source_b);
        return;
    }
    int source = dup(source_a);
    int target = dup(source_a);
    CHECK(source >= 0 && target >= 0, "create mutating source and target");
    if (source < 0 || target < 0) {
        if (source >= 0) close(source);
        if (target >= 0) close(target);
        close(source_b); close(source_a);
        return;
    }

    mutating_source_race_t race = {
        .source_a = source_a, .source_b = source_b, .mutating_source = source
    };
    pthread_t thread;
    int err = pthread_create(&thread, NULL, mutate_tracked_source, &race);
    CHECK(err == 0, "pthread_create for mutating source returned %d", err);
    if (err) {
        close(target); close(source); close(source_b); close(source_a);
        return;
    }
    atomic_store_explicit(&race.start, 1, memory_order_release);
    while (atomic_load_explicit(&race.mutations, memory_order_acquire) < 32 &&
           !atomic_load_explicit(&race.failed, memory_order_acquire)) { }

    for (int i = 0; i < 256; i++) {
        uint64_t before = 0, after = 0;
        CHECK(fdinfo_id(target, &before), "read mutating-source target before alias");
        int rc = dup2(source, target);
        CHECK(fdinfo_id(target, &after), "read mutating-source target after alias");
        if (rc == target)
            CHECK(is_fake(target), "successful mutating-source alias was untracked at %d", i);
        else
            CHECK(after == before, "failed mutating-source alias changed target at %d", i);
    }
    atomic_store_explicit(&race.stop, 1, memory_order_release);
    CHECK(pthread_join(thread, NULL) == 0, "pthread_join for mutating source");
    CHECK(!atomic_load_explicit(&race.failed, memory_order_acquire),
          "tracked source mutator failed");
    close(target);
    close(source);
    close(source_b);
    close(source_a);
}

static void test_transient_pin_failure(void) {
    int fake = fake_open();
    CHECK(fake >= 0, "open for transient pin-failure test");
    if (fake < 0) return;

    struct rlimit saved, limited;
    if (getrlimit(RLIMIT_NOFILE, &saved) < 0) {
        CHECK(0, "getrlimit RLIMIT_NOFILE");
        close(fake);
        return;
    }
    limited = saved;
    limited.rlim_cur = 0;
    if (setrlimit(RLIMIT_NOFILE, &limited) < 0) {
        CHECK(0, "setrlimit RLIMIT_NOFILE to zero");
        close(fake);
        return;
    }
    errno = 0;
    CHECK(!is_fake(fake) && errno == EMFILE,
          "EMFILE pin failure did not fail classification transiently");
    if (setrlimit(RLIMIT_NOFILE, &saved) < 0) {
        CHECK(0, "restore RLIMIT_NOFILE");
        (void)syscall(SYS_close, fake);
        return;
    }
    CHECK(is_fake(fake), "transient EMFILE pin failure retired a valid record");
    close(fake);
}

static void test_transient_alias_failure(void) {
    int fake = fake_open();
    int target2 = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    int target3 = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    CHECK(fake >= 0 && target2 >= 0 && target3 >= 0,
          "open fds for transient alias test");
    if (fake < 0 || target2 < 0 || target3 < 0) {
        if (fake >= 0) close(fake);
        if (target2 >= 0) close(target2);
        if (target3 >= 0) close(target3);
        return;
    }
    uint64_t before2 = 0, before3 = 0, after2 = 0, after3 = 0;
    CHECK(fdinfo_id(target2, &before2) && fdinfo_id(target3, &before3),
          "capture transient alias targets");

    struct rlimit saved, limited;
    if (getrlimit(RLIMIT_NOFILE, &saved) < 0) {
        CHECK(0, "getrlimit for transient alias test");
        close(target3); close(target2); close(fake);
        return;
    }
    limited = saved;
    limited.rlim_cur = 0;
    if (setrlimit(RLIMIT_NOFILE, &limited) < 0) {
        CHECK(0, "limit descriptors for transient alias test");
        close(target3); close(target2); close(fake);
        return;
    }
    errno = 0;
    CHECK(dup2(fake, target2) < 0 && errno == EMFILE,
          "dup2 did not fail before replacement on transient identity error");
    errno = 0;
    CHECK(dup3(fake, target3, O_CLOEXEC) < 0 && errno == EMFILE,
          "dup3 did not fail before replacement on transient identity error");
    if (setrlimit(RLIMIT_NOFILE, &saved) < 0) {
        CHECK(0, "restore RLIMIT_NOFILE after transient alias test");
        (void)syscall(SYS_close, target3);
        (void)syscall(SYS_close, target2);
        (void)syscall(SYS_close, fake);
        return;
    }
    CHECK(fdinfo_id(target2, &after2) && after2 == before2,
          "failed transient dup2 changed target");
    CHECK(fdinfo_id(target3, &after3) && after3 == before3,
          "failed transient dup3 changed target");
    CHECK(is_fake(fake), "transient alias failures retired fake source");
    close(target3);
    close(target2);
    close(fake);
}

static int fill_fd_holes(int fillers[64], int* count) {
    *count = 0;
    for (;;) {
        int highest = -1, hole = -1;
        for (int fd = 0; fd < MAX_SCAN_FD; fd++) {
            if (fcntl(fd, F_GETFD) >= 0)
                highest = fd;
            else if (errno == EBADF && hole < 0)
                hole = fd;
        }
        if (highest < 0 || hole < 0 || hole > highest) return highest;
        if (*count >= 64) { errno = EMFILE; return -1; }
        int filler = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        if (filler < 0) return -1;
        fillers[(*count)++] = filler;
    }
}

static void test_near_limit_alias_one(int use_dup3) {
    int source = fake_open();
    int target = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    CHECK(source >= 0 && target >= 0, "open near-limit alias fds");
    if (source < 0 || target < 0) {
        if (source >= 0) close(source);
        if (target >= 0) close(target);
        return;
    }
    int fillers[64], filler_count = 0;
    int highest = fill_fd_holes(fillers, &filler_count);
    CHECK(highest >= 0, "fill fd holes for near-limit alias");
    if (highest < 0) { close(target); close(source); return; }

    struct rlimit saved, limited;
    if (getrlimit(RLIMIT_NOFILE, &saved) < 0 || (rlim_t)(highest + 3) > saved.rlim_cur) {
        CHECK(0, "near-limit RLIMIT_NOFILE prerequisites");
        for (int i = 0; i < filler_count; i++) close(fillers[i]);
        close(target); close(source);
        return;
    }
    limited = saved;
    limited.rlim_cur = (rlim_t)highest + 3;
    if (setrlimit(RLIMIT_NOFILE, &limited) < 0) {
        CHECK(0, "set near-limit RLIMIT_NOFILE");
        for (int i = 0; i < filler_count; i++) close(fillers[i]);
        close(target); close(source);
        return;
    }
    int rc = use_dup3 ? dup3(source, target, O_CLOEXEC) : dup2(source, target);
    int alias_error = errno;
    if (setrlimit(RLIMIT_NOFILE, &saved) < 0) {
        CHECK(0, "restore near-limit RLIMIT_NOFILE");
        for (int i = 0; i < filler_count; i++) (void)syscall(SYS_close, fillers[i]);
        (void)syscall(SYS_close, target);
        (void)syscall(SYS_close, source);
        return;
    }
    CHECK(rc == target, "near-limit %s failed after target replacement (errno=%d)",
          use_dup3 ? "dup3" : "dup2", alias_error);
    CHECK(rc != target || is_fake(target), "near-limit alias succeeded untracked");
    for (int i = 0; i < filler_count; i++) close(fillers[i]);
    close(target);
    close(source);
}

static void test_near_limit_aliases(void) {
    test_near_limit_alias_one(0);
    test_near_limit_alias_one(1);
}

typedef struct {
    int source;
    int replacement;
    atomic_int go;
    int result;
    int error;
} source_reuse_t;

static void* raw_close_and_reuse_source(void* arg) {
    source_reuse_t* race = arg;
    while (!atomic_load_explicit(&race->go, memory_order_acquire)) { }
    if (syscall(SYS_close, race->source) < 0) {
        race->result = -1;
        race->error = errno;
        return NULL;
    }
    race->result = (int)syscall(SYS_dup3, race->replacement, race->source, O_CLOEXEC);
    race->error = errno;
    return NULL;
}

static void test_source_close_reuse_stress(void) {
    for (int i = 0; i < 128; i++) {
        int source = fake_open();
        int target = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        int replacement = open("/dev/null", O_RDONLY | O_CLOEXEC);
        CHECK(source >= 0 && target >= 0 && replacement >= 0,
              "open fds for source reuse iteration %d", i);
        if (source < 0 || target < 0 || replacement < 0) {
            if (source >= 0) close(source);
            if (target >= 0) close(target);
            if (replacement >= 0) close(replacement);
            return;
        }
        uint64_t source_id = 0, target_before = 0;
        CHECK(fdinfo_id(source, &source_id) && fdinfo_id(target, &target_before),
              "capture source reuse identities at iteration %d", i);

        source_reuse_t race = { .source = source, .replacement = replacement };
        pthread_t thread;
        int err = pthread_create(&thread, NULL, raw_close_and_reuse_source, &race);
        CHECK(err == 0, "pthread_create for source reuse returned %d", err);
        if (err) { close(replacement); close(target); close(source); return; }

        atomic_store_explicit(&race.go, 1, memory_order_release);
        errno = 0;
        int alias = (i & 1) ? dup3(source, target, O_CLOEXEC) : dup2(source, target);
        int alias_error = errno;
        CHECK(pthread_join(thread, NULL) == 0, "pthread_join for source reuse");
        CHECK(race.result == source,
              "raw source reuse failed at iteration %d (result=%d errno=%d)",
              i, race.result, race.error);

        if (alias < 0) {
            uint64_t target_after = 0;
            CHECK(fdinfo_id(target, &target_after) && target_after == target_before,
                  "failed alias changed target at iteration %d (errno=%d)", i, alias_error);
        } else {
            uint64_t target_after = 0;
            int has_eventfd_id = fdinfo_id(target, &target_after);
            CHECK(fcntl(target, F_GETFD) >= 0,
                  "successful alias left target closed at iteration %d", i);
            CHECK(!has_eventfd_id || target_after == source_id,
                  "successful alias copied unrelated eventfd at iteration %d", i);
        }
        close(source);
        close(target);
        close(replacement);
    }
}

static void test_table_full(void) {
    int fds[MAX_FAKE_FDS];
    for (int i = 0; i < MAX_FAKE_FDS; i++) fds[i] = -1;
    int opened = 0;
    for (; opened < MAX_FAKE_FDS; opened++) {
        fds[opened] = fake_open();
        if (fds[opened] < 0) break;
    }
    CHECK(opened == MAX_FAKE_FDS, "only %d/%d fake fds opened", opened, MAX_FAKE_FDS);

    int target = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    uint64_t target_before = 0, target_after = 0;
    CHECK(target >= 0 && fdinfo_id(target, &target_before),
          "table-full normal dup2 target");
    if (target >= 0 && opened > 0) {
        errno = 0;
        CHECK(dup2(fds[0], target) < 0 && errno == EMFILE,
              "table-full fake dup2 did not fail EMFILE");
        CHECK(fdinfo_id(target, &target_after) && target_after == target_before,
              "table-full fake dup2 changed newfd");
    }

    errno = 0;
    int extra = fake_open();
    CHECK(extra < 0 && errno == EMFILE, "65th fake open result=%d", extra);
    if (extra >= 0) close(extra);
    if (target >= 0) close(target);
    for (int i = 0; i < opened; i++) close(fds[i]);
}

int main(void) {
    CHECK(setenv("DRM_AHB_NODE", "card9", 1) == 0, "set DRM_AHB_NODE");
    test_fd_zero();
    test_dup_and_guard();
    test_raw_close_no_reuse();
    test_raw_close_reuse_devnull();
    test_raw_close_reuse_eventfd();
    test_close_range();
    test_normal_dup2_over_fake();
    test_normal_dup2_race();
    test_tracked_alias_replacement_race();
    test_mutating_source_alias();
    test_transient_pin_failure();
    test_transient_alias_failure();
    test_near_limit_aliases();
    test_source_close_reuse_stress();
    test_table_full();
    if (failures) {
        fprintf(stderr, "DRM_FD_REGISTRY=FAIL failures=%d\n", failures);
        return 1;
    }
    puts("DRM_FD_REGISTRY=PASS");
    return 0;
}

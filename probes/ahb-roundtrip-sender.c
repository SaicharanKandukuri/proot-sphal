#include <android/hardware_buffer.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define WIDTH 3u
#define HEIGHT 2u
#define SOCKET_PATH "/data/data/com.termux/files/usr/tmp/ahb-roundtrip.sock"

static const uint8_t pattern[HEIGHT][WIDTH][4] = {
    {{17, 34, 51, 255}, {68, 85, 102, 255}, {119, 136, 153, 255}},
    {{170, 187, 204, 255}, {221, 238, 15, 255}, {32, 49, 66, 255}},
};

static int fail(const char *stage, int error)
{
    fprintf(stderr, "RESULT=FAIL stage=%s error=%d (%s)\n", stage, error,
            strerror(error));
    return 1;
}

static int wait_fence(int fd)
{
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    int rc;

    do {
        rc = poll(&pfd, 1, 5000);
    } while (rc < 0 && errno == EINTR);
    if (rc == 0) {
        errno = ETIMEDOUT;
        return -1;
    }
    return rc < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
    const char *path = argc == 2 ? argv[1] : SOCKET_PATH;
    AHardwareBuffer_Desc requested = {
        .width = WIDTH, .height = HEIGHT, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage = AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
                 AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,
    };
    AHardwareBuffer_Desc actual;
    AHardwareBuffer *buffer = NULL;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    void *mapping = NULL;
    int fence = -1, sock = -1, rc, status = 1;
    char result;

    if (argc > 2)
        return fail("arguments", EINVAL);
    if (strlen(path) >= sizeof(address.sun_path))
        return fail("socket_path", ENAMETOOLONG);
    rc = AHardwareBuffer_allocate(&requested, &buffer);
    if (rc != 0 || buffer == NULL)
        return fail("allocate", rc != 0 ? rc : EIO);

    memset(&actual, 0, sizeof(actual));
    AHardwareBuffer_describe(buffer, &actual);
    if (actual.width != WIDTH || actual.height != HEIGHT || actual.layers != 1 ||
        actual.format != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM ||
        (actual.usage & requested.usage) != requested.usage ||
        actual.stride < WIDTH) {
        fail("describe", EPROTO);
        goto out;
    }
    printf("DESC width=%u height=%u layers=%u format=%u stride=%u usage=0x%llx\n",
           actual.width, actual.height, actual.layers, actual.format,
           actual.stride, (unsigned long long)actual.usage);

    rc = AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
                              -1, NULL, &mapping);
    if (rc != 0 || mapping == NULL) {
        fail("lock", rc != 0 ? rc : EIO);
        goto out;
    }
    for (uint32_t y = 0; y < HEIGHT; ++y)
        memcpy((uint8_t *)mapping + (size_t)y * actual.stride * 4,
               pattern[y], sizeof(pattern[y]));
    rc = AHardwareBuffer_unlock(buffer, &fence);
    mapping = NULL;
    if (rc != 0) {
        fail("unlock", rc);
        goto out;
    }
    if (fence >= 0) {
        if (wait_fence(fence) != 0) {
            fail("unlock_fence", errno);
            goto out;
        }
        puts("UNLOCK_FENCE=WAITED");
        close(fence);
        fence = -1;
    } else
        puts("UNLOCK_FENCE=NONE");

    sock = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sock < 0) {
        fail("socket", errno);
        goto out;
    }
    memcpy(address.sun_path, path, strlen(path) + 1);
    if (connect(sock, (struct sockaddr *)&address, sizeof(address)) != 0) {
        fail("connect", errno);
        goto out;
    }
    rc = AHardwareBuffer_sendHandleToUnixSocket(buffer, sock);
    if (rc != 0) {
        fail("send_handle", rc);
        goto out;
    }
    do {
        rc = read(sock, &result, 1);
    } while (rc < 0 && errno == EINTR);
    if (rc != 1) {
        fail("receiver_result", rc < 0 ? errno : EPIPE);
        goto out;
    }
    if (result != 'P') {
        fail("receiver", EIO);
        goto out;
    }
    puts("RESULT=PASS transport=unix_socket pattern=3x2_rgba8");
    status = 0;

out:
    if (mapping != NULL)
        AHardwareBuffer_unlock(buffer, NULL);
    if (fence >= 0)
        close(fence);
    if (sock >= 0)
        close(sock);
    AHardwareBuffer_release(buffer);
    return status;
}

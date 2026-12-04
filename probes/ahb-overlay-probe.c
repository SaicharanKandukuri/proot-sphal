#include <android/hardware_buffer.h>
#include <inttypes.h>
#include <stdio.h>

int main(int argc, char **argv) {
    uint32_t width, height;
    if (argc != 3 || sscanf(argv[1], "%u", &width) != 1 ||
        sscanf(argv[2], "%u", &height) != 1 || !width || !height) {
        fprintf(stderr, "Usage: %s WIDTH HEIGHT\n", argv[0]);
        return 2;
    }
    const uint32_t formats[] = {
        AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        5 // ZenFox's private BGRA format; not a public NDK enum.
    };
    for (unsigned i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        for (unsigned overlay = 0; overlay <= 1; overlay++) {
            for (unsigned cpu_read = 0; cpu_read <= 1; cpu_read++) {
                AHardwareBuffer_Desc desc = {
                    .width = width,
                    .height = height,
                    .layers = 1,
                    .format = formats[i],
                    .usage = AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER |
                        AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                        (overlay ? AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY : 0) |
                        (cpu_read ? AHARDWAREBUFFER_USAGE_CPU_READ_RARELY : 0)
                };
                AHardwareBuffer *buffer = NULL;
                int supported = AHardwareBuffer_isSupported(&desc);
                int allocated = AHardwareBuffer_allocate(&desc, &buffer);
                if (buffer) {
                    AHardwareBuffer_describe(buffer, &desc);
                    AHardwareBuffer_release(buffer);
                }
                printf("format=%u overlay=%u cpu-read=%u supported=%d alloc=%d stride=%u usage=0x%" PRIx64 "\n",
                    formats[i], overlay, cpu_read, supported, allocated, desc.stride, desc.usage);
            }
        }
    }
    return 0;
}

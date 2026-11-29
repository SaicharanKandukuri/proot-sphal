#define _GNU_SOURCE
#define CL_TARGET_OPENCL_VERSION 100
#include <CL/cl.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK_CL(call) do { \
    cl_int check_error = (call); \
    if (check_error != CL_SUCCESS) { \
        fprintf(stderr, "%s failed: %d\n", #call, check_error); \
        goto cleanup; \
    } \
} while (0)

static void print_device_string(cl_device_id device, cl_device_info key, const char* label) {
    char value[512] = {0};
    if (clGetDeviceInfo(device, key, sizeof value, value, NULL) == CL_SUCCESS)
        printf("%s=%s\n", label, value);
}

static int run_cycle(int cycle) {
    cl_int error = CL_SUCCESS;
    cl_uint platform_count = 0, device_count = 0;
    cl_platform_id* platforms = NULL;
    cl_device_id device = NULL;
    cl_context context = NULL;
    cl_command_queue queue = NULL;
    cl_mem input = NULL, output = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    int result = 1;
    enum { ELEMENTS = 64 };
    int host_input[ELEMENTS], host_output[ELEMENTS];
    const char* source =
        "__kernel void double_values(__global const int* in, __global int* out) {"
        "  size_t i = get_global_id(0); out[i] = in[i] * 2;"
        "}";

    CHECK_CL(clGetPlatformIDs(0, NULL, &platform_count));
    if (!platform_count) { fprintf(stderr, "cycle %d: no OpenCL platforms\n", cycle); goto cleanup; }
    platforms = calloc(platform_count, sizeof *platforms);
    if (!platforms) goto cleanup;
    CHECK_CL(clGetPlatformIDs(platform_count, platforms, NULL));
    CHECK_CL(clGetDeviceIDs(platforms[0], CL_DEVICE_TYPE_ALL, 1, &device, &device_count));
    if (!device_count) { fprintf(stderr, "cycle %d: no OpenCL devices\n", cycle); goto cleanup; }
    if (cycle == 1) {
        print_device_string(device, CL_DEVICE_NAME, "OPENCL_DEVICE");
        print_device_string(device, CL_DEVICE_VERSION, "OPENCL_VERSION");
    }

    context = clCreateContext(NULL, 1, &device, NULL, NULL, &error);
    if (!context || error != CL_SUCCESS) { fprintf(stderr, "clCreateContext: %d\n", error); goto cleanup; }
    queue = clCreateCommandQueue(context, device, 0, &error);
    if (!queue || error != CL_SUCCESS) { fprintf(stderr, "clCreateCommandQueue: %d\n", error); goto cleanup; }
    for (int i = 0; i < ELEMENTS; i++) host_input[i] = i - 17;
    memset(host_output, 0, sizeof host_output);
    input = clCreateBuffer(context, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                           sizeof host_input, host_input, &error);
    if (!input || error != CL_SUCCESS) { fprintf(stderr, "clCreateBuffer(input): %d\n", error); goto cleanup; }
    output = clCreateBuffer(context, CL_MEM_WRITE_ONLY, sizeof host_output, NULL, &error);
    if (!output || error != CL_SUCCESS) { fprintf(stderr, "clCreateBuffer(output): %d\n", error); goto cleanup; }
    program = clCreateProgramWithSource(context, 1, &source, NULL, &error);
    if (!program || error != CL_SUCCESS) { fprintf(stderr, "clCreateProgramWithSource: %d\n", error); goto cleanup; }
    error = clBuildProgram(program, 1, &device, NULL, NULL, NULL);
    if (error != CL_SUCCESS) {
        char log[4096] = {0};
        clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
        fprintf(stderr, "clBuildProgram: %d\n%s\n", error, log);
        goto cleanup;
    }
    kernel = clCreateKernel(program, "double_values", &error);
    if (!kernel || error != CL_SUCCESS) { fprintf(stderr, "clCreateKernel: %d\n", error); goto cleanup; }
    CHECK_CL(clSetKernelArg(kernel, 0, sizeof input, &input));
    CHECK_CL(clSetKernelArg(kernel, 1, sizeof output, &output));
    size_t global = ELEMENTS;
    CHECK_CL(clEnqueueNDRangeKernel(queue, kernel, 1, NULL, &global, NULL, 0, NULL, NULL));
    CHECK_CL(clEnqueueReadBuffer(queue, output, CL_TRUE, 0, sizeof host_output,
                                 host_output, 0, NULL, NULL));
    for (int i = 0; i < ELEMENTS; i++) if (host_output[i] != host_input[i] * 2) {
        fprintf(stderr, "cycle %d result mismatch at %d: %d != %d\n",
                cycle, i, host_output[i], host_input[i] * 2);
        goto cleanup;
    }
    result = 0;

cleanup:
#define RELEASE_CL(object, release_fn) do { \
    if (object) { \
        cl_int release_error = release_fn(object); \
        if (release_error != CL_SUCCESS) { \
            fprintf(stderr, "%s failed in cycle %d: %d\n", #release_fn, cycle, release_error); \
            result = 1; \
        } \
    } \
} while (0)
    RELEASE_CL(kernel, clReleaseKernel);
    RELEASE_CL(program, clReleaseProgram);
    RELEASE_CL(output, clReleaseMemObject);
    RELEASE_CL(input, clReleaseMemObject);
    RELEASE_CL(queue, clReleaseCommandQueue);
    RELEASE_CL(context, clReleaseContext);
#undef RELEASE_CL
    free(platforms);
    if (!result) printf("OPENCL_CYCLE_%d=PASS\n", cycle);
    return result;
}

static void* lifecycle_worker(void* unused) {
    (void)unused;
    for (int cycle = 1; cycle <= 5; cycle++)
        if (run_cycle(cycle)) return (void*)1;
    return NULL;
}

int main(void) {
    const char* expected_shim = getenv("OPENCL_SHIM_EXPECTED");
    if (!expected_shim || expected_shim[0] != '/') {
        fputs("OPENCL_SHIM_EXPECTED must be the exact absolute staged shim path\n", stderr);
        return 1;
    }
    Dl_info provenance = {0};
    if (!dladdr((void*)clGetPlatformIDs, &provenance) || !provenance.dli_fname) {
        fputs("OpenCL trampoline provenance unavailable\n", stderr);
        return 1;
    }
    printf("OPENCL_SHIM_EXPECTED=%s\nOPENCL_SHIM_ACTUAL=%s\n",
           expected_shim, provenance.dli_fname);
    if (strcmp(provenance.dli_fname, expected_shim) != 0) {
        fputs("OpenCL trampoline did not resolve from the exact staged shim\n", stderr);
        return 1;
    }

    pthread_t thread;
    int error = pthread_create(&thread, NULL, lifecycle_worker, NULL);
    if (error) {
        fprintf(stderr, "pthread_create failed: %d\n", error);
        return 1;
    }
    void* worker_result = NULL;
    error = pthread_join(thread, &worker_result);
    if (error || worker_result) {
        fprintf(stderr, "OpenCL lifecycle worker failed: join=%d result=%p\n",
                error, worker_result);
        return 1;
    }
    puts("OPENCL_BASELINE=PASS cycles=5 pthread=1");
    return 0;
}

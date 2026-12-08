#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void* (*cl_resolve_fn)(void*, const char*);
extern const char* cl_shim_test_resolve(void*, cl_resolve_fn);
extern const char* cl_shim_test_provider(void);

static const char* missing_name;

static void* contract_resolve(void* handle, const char* name) {
    (void)handle;
    if (missing_name && strcmp(name, missing_name) == 0) return NULL;
    return (void*)(uintptr_t)1;
}

int main(void) {
    unsetenv("HYBRIS_TLS_PRELOAD");
    if (cl_shim_test_provider()) {
        fputs("unset HYBRIS_TLS_PRELOAD was accepted\n", stderr);
        return 1;
    }
    setenv("HYBRIS_TLS_PRELOAD", "/tmp/libGLES_mali.so", 1);
    if (cl_shim_test_provider()) {
        fputs("non-vendor HYBRIS_TLS_PRELOAD was accepted\n", stderr);
        return 1;
    }
    const char* vendor = "/vendor/lib64/egl/libGLES_mali.so";
    setenv("HYBRIS_TLS_PRELOAD", vendor, 1);
    if (!cl_shim_test_provider() || strcmp(cl_shim_test_provider(), vendor) != 0) {
        fputs("vendor provider selection failed\n", stderr);
        return 1;
    }
    const char* odm = "/odm/lib64/egl/libGLES_mali.so";
    setenv("HYBRIS_TLS_PRELOAD", odm, 1);
    if (!cl_shim_test_provider() || strcmp(cl_shim_test_provider(), odm) != 0) {
        fputs("runtime provider change was not observed\n", stderr);
        return 1;
    }

    missing_name = NULL;
    const char* missing = cl_shim_test_resolve(NULL, contract_resolve);
    if (missing) {
        fprintf(stderr, "unexpected missing baseline symbol: %s\n", missing);
        return 1;
    }

    missing_name = "clCreateImage3D";
    missing = cl_shim_test_resolve(NULL, contract_resolve);
    if (!missing || strcmp(missing, missing_name) != 0) {
        fprintf(stderr, "missing-symbol contract failed: expected %s, got %s\n",
                missing_name, missing ? missing : "success");
        return 1;
    }

    puts("OPENCL_RESOLVER_CONTRACT=PASS");
    return 0;
}

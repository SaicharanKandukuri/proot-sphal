# AOSP Vulkan loader boundary

Reviewed against AOSP `frameworks/native` commit
`4f463a6b1de9198963dc6aff74154a504ba3f8f6` on 2026-10-19.

Android's platform Vulkan loader remains the behavioral reference for the
`hwvulkan_device_t` contract, dispatch, promoted extensions, and create-info
handling. It is not shipped as the guest loader in this project.

The platform loader is built for Bionic and Android native-window surfaces.
This package instead uses ZenFox's AArch64 glibc loader, which integrates XCB
WSI and calls the vendor HAL through libhybris:

```text
Linux application
  -> ZenFox glibc Vulkan/XCB loader
  -> libhybris Android linker boundary
  -> vendor Vulkan HAL
```

The loader reads `GetInstanceProcAddr` from the named `hwvulkan_device_t`
field, not guessed vtable offsets. The local patch requires that pointer and
the returned `vkCreateInstance` pointer to resolve to the same executable,
non-writable, non-deleted `/vendor` or `/odm` mapping, and requires an invalid
function name to return `NULL`.

These checks enforce the expected ABI shape and reject accidental bad pointers.
They are not a security boundary and do not make an untrusted vendor HAL safe.
Behavior that diverges from the AOSP contract must be treated as a ZenFox
compatibility issue and qualified on the target device.

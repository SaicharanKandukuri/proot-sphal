#!/bin/sh
# Wayland smoke test for a running compositor inside the PRoot guest.
# Usage: proot-wayland-run <sphal> sh scripts/wayland-smoke.sh
# See docs/WAYLAND.md.
set -u

OUT=${OUT:-${TMPDIR:-/tmp}/proot-sphal-wayland-$(date +%Y%m%dT%H%M%S)}
TIMEOUT=${TIMEOUT:-15}
failed=0
skipped=0

log() { printf '== %s\n' "$*"; }
skip() { printf 'skip: %s\n' "$*"; skipped=$((skipped + 1)); }
fail() { printf 'FAIL: %s\n' "$*" >&2; failed=$((failed + 1)); }

command -v timeout >/dev/null 2>&1 || {
    printf 'wayland-smoke: timeout is required\n' >&2
    exit 2
}

mkdir -p "$OUT"
log "wayland display: ${WAYLAND_DISPLAY:-unset}"
log "runtime dir: ${XDG_RUNTIME_DIR:-unset}"
log "logs: $OUT"

# run_case <name> <required|optional> <command...>
run_case()
{
    name=$1
    mode=$2
    shift 2
    if ! command -v "$1" >/dev/null 2>&1; then
        skip "$name ($1 not installed)"
        return
    fi
    log "$name: $*"
    timeout "$TIMEOUT" "$@" >"$OUT/$name.log" 2>&1
    status=$?
    # 124 is expected for clients that run until the timeout.
    if [ "$status" -eq 0 ] || [ "$status" -eq 124 ]; then
        printf 'ok: %s\n' "$name"
    elif [ "$mode" = optional ]; then
        skip "$name (exit $status, see $OUT/$name.log)"
    else
        fail "$name (exit $status, see $OUT/$name.log)"
    fi
}

SPHAL=${SPHAL:-/vendor/lib64/egl/libGLES_mali.so}
PROOT_SPHAL_RUN=${PROOT_SPHAL_RUN:-/opt/proot-sphal/bin/proot-sphal-run}

run_case wayland-info required wayland-info
run_case simple-egl required weston-simple-egl
# DMABUF test clients need the fake render node, which is opt-in.
if [ -r "$SPHAL" ] && [ -x "$PROOT_SPHAL_RUN" ]; then
    run_case dmabuf-egl required env PROOT_SPHAL_DRM=1 \
        "$PROOT_SPHAL_RUN" "$SPHAL" weston-simple-dmabuf-egl
else
    skip "dmabuf-egl (no SPHAL launcher: $PROOT_SPHAL_RUN $SPHAL)"
fi
run_case vkcube required vkcube --wsi wayland --c 200
run_case glmark2 optional glmark2-es2-wayland -b :duration=5
run_case gtk4-demo optional gtk4-demo --run=basic
run_case mpv optional mpv --no-config --vo=gpu --gpu-context=wayland \
    --frames=120 --really-quiet "av://lavfi:testsrc2=size=1280x720:rate=60"

printf '\n== summary: %d failed, %d skipped\n' "$failed" "$skipped"
[ "$failed" -eq 0 ]

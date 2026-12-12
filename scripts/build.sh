#!/usr/bin/env bash
set -euo pipefail

usage()
{
    cat >&2 <<'EOF'
Usage: build.sh OUTPUT_DIRECTORY

Build the complete pinned AArch64 PRoot Mali stack: libhybris plus the qualified
ZenFox Vulkan, GBM, GLES, EGL, GL, GLU, GLUT, GLFW and OpenCL targets.
OUTPUT_DIRECTORY must not already exist.
EOF
}

(($# == 1)) || { usage; exit 2; }

script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
repo_root=$(CDPATH='' cd -- "$script_dir/.." && pwd)
lock=$repo_root/build/source-lock.json
output=$1
[[ $output == /* ]] || output=$PWD/$output
[[ ! -e $output ]] || {
    printf 'build: output already exists: %s\n' "$output" >&2
    exit 2
}
mkdir -p "$output/src" "$output/stage"

source_field()
{
    python3 - "$lock" "$1" "$2" <<'PY'
import json
import sys

with open(sys.argv[1], encoding="utf-8") as handle:
    lock = json.load(handle)
print(lock["sources"][sys.argv[2]][sys.argv[3]])
PY
}

fetch_locked()
{
    local name=$1 url revision destination
    url=$(source_field "$name" url)
    revision=$(source_field "$name" revision)
    destination=$output/src/$name
    git init -q "$destination"
    git -C "$destination" remote add origin "$url"
    git -C "$destination" fetch -q --depth=1 origin "$revision"
    git -C "$destination" checkout -q --detach FETCH_HEAD
    [[ $(git -C "$destination" rev-parse HEAD) == "$revision" ]] || {
        printf 'build: revision mismatch for %s\n' "$name" >&2
        exit 3
    }
}

for source in libhybris android_headers mali_termux_wsi vulkan_headers spirv_cross; do
    fetch_locked "$source"
done

for patch in "$repo_root"/patches/libhybris/*.patch; do
    git -C "$output/src/libhybris" apply --check "$patch"
    git -C "$output/src/libhybris" apply "$patch"
done
git -C "$output/src/libhybris" diff --check

zenfox_patches=(
    0015-rebase-glibc-stack-on-wayland-wsi.patch
    0016-fake-drm-on-wayland-wsi.patch
)
for patch_name in "${zenfox_patches[@]}"; do
    patch=$repo_root/patches/mali-termux-wsi/$patch_name
    git -C "$output/src/mali_termux_wsi" apply --check "$patch"
    git -C "$output/src/mali_termux_wsi" apply "$patch"
done
git -C "$output/src/mali_termux_wsi" diff --check

dockerfile=$repo_root/build/Dockerfile.arm64
image=${PROOT_SPHAL_BUILD_IMAGE:-proot-sphal-build:$(git hash-object "$dockerfile")}
docker image inspect "$image" >/dev/null 2>&1 || \
    docker build --platform linux/arm64 -t "$image" \
        -f "$dockerfile" "$repo_root/build"

source_date_epoch=$(git -C "$output/src/libhybris" show -s --format=%ct HEAD)
docker run --rm --platform linux/arm64 \
    --volume "$repo_root:/repo:ro" \
    --volume "$output:/work" \
    --env LC_ALL=C \
    --env TZ=UTC \
    --env SOURCE_DATE_EPOCH="$source_date_epoch" \
    "$image" \
    bash -euo pipefail -c '
        prefix=/work/stage/opt/proot-sphal

        cd /work/src/libhybris/hybris
        ./autogen.sh
        ./configure \
            --prefix=/opt/proot-sphal \
            --libdir=/opt/proot-sphal/lib \
            --with-android-headers=/work/src/android_headers \
            --with-default-hybris-ld-library-path=/system/lib64:/system_ext/lib64:/product/lib64:/vendor/lib64:/vendor/lib64/egl:/vendor/lib64/hw:/odm/lib64:/apex/com.android.runtime/lib64/bionic \
            --enable-arch=arm64 \
            --enable-mali-quirks \
            --enable-property-cache \
            --enable-experimental \
            --enable-relocatable-runtime \
            --disable-debug \
            CFLAGS="-O2 -g0 -Wa,--noexecstack -fPIC -ffile-prefix-map=/work=." \
            CXXFLAGS="-O2 -g0 -Wa,--noexecstack -fPIC -ffile-prefix-map=/work=." \
            LDFLAGS="-Wl,-z,noexecstack"
        make -C common -j"$(nproc)"
        make -C hardware -j"$(nproc)"
        make -C common DESTDIR=/work/stage install
        make -C hardware DESTDIR=/work/stage install

        install -d "$prefix/bin" "$prefix/include" "$prefix/lib/zenfox"
        cc -O2 -g0 -Wall -Wextra -Werror -fPIC -shared \
            -Wl,-soname,libproot-sphal.so.0 \
            -I/repo/include /repo/src/proot_sphal.c \
            -L"$prefix/lib" -lhybris-common \
            -o "$prefix/lib/libproot-sphal.so.0"
        ln -s libproot-sphal.so.0 "$prefix/lib/libproot-sphal.so"
        cc -O2 -g0 -Wall -Wextra -Werror \
            -I/repo/include /repo/tools/sphal-probe.c \
            -L"$prefix/lib" -Wl,-rpath-link,"$prefix/lib" \
            -lproot-sphal -lhybris-common \
            -o "$prefix/bin/sphal-probe"
        install -m 0644 /repo/include/proot_sphal.h "$prefix/include/"
        install -m 0755 /repo/scripts/proot-sphal-run "$prefix/bin/"
        install -m 0755 /repo/scripts/proot-vulkan-x11-run "$prefix/bin/"
        install -m 0755 /repo/scripts/proot-wayland-run "$prefix/bin/"

        cmake -S /work/src/spirv_cross -B /work/build/spirv-cross -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX=/work/spirv-cross-install \
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
            -DSPIRV_CROSS_CLI=OFF \
            -DSPIRV_CROSS_ENABLE_TESTS=OFF \
            -DSPIRV_CROSS_SHARED=OFF \
            -DSPIRV_CROSS_STATIC=ON
        cmake --build /work/build/spirv-cross --parallel "$(nproc)"
        cmake --install /work/build/spirv-cross

        CFLAGS="-O2 -g0 -Wall -fPIC -ffile-prefix-map=/work=. -D_LARGEFILE64_SOURCE -include /work/src/android_headers/android/log.h -I/work/src/vulkan_headers/include -I/work/src/android_headers -I/work/spirv-cross-install/include" \
        CXXFLAGS="-O2 -g0 -Wall -fPIC -ffile-prefix-map=/work=. -D_LARGEFILE64_SOURCE -include /work/src/android_headers/android/log.h -I/work/src/vulkan_headers/include -I/work/src/android_headers -I/work/spirv-cross-install/include" \
        LDFLAGS="-L/work/spirv-cross-install/lib -Wl,-z,noexecstack" \
            make -C /work/src/mali_termux_wsi -j"$(nproc)" \
                GLIBC=1 TARGET=aarch64-linux-gnu PREFIX=/usr \
                SCANNER=/usr/bin/wayland-scanner \
                vulkan gbm drm gles gles1 egl gl glu glut glfw cl vg \
                build/bc_glsl/stamp

        shader_dir=/work/src/mali_termux_wsi/API/Vulkan/bc_shaders
        install -d "$shader_dir"
        for shader in /work/src/mali_termux_wsi/build/bc_glsl/*.comp; do
            name=${shader##*/}
            output=$shader_dir/${name%.comp}.spv
            glslangValidator -V --target-env vulkan1.1 "$shader" -o "$output" >/dev/null
            spirv-opt -O "$output" -o "$output.opt"
            mv "$output.opt" "$output"
            spirv-val "$output"
        done

        zenfox=$prefix/lib/zenfox
        zenfox_drm=$prefix/lib/zenfox-drm
        zenfox_opencl=$prefix/lib/zenfox-opencl
        install -d "$zenfox_drm" "$zenfox_opencl"
        install -m 0755 /work/src/mali_termux_wsi/build/libvulkan.so.1 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libgbm.so.1 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libdrm.so.2 "$zenfox_drm/"
        install -m 0755 /work/src/mali_termux_wsi/build/libGLESv2.so.2 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libGLESv1_CM.so.1 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libEGL.so.1 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libGL.so.1 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libGLU.so.1 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libglut.so.3 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libglfw.so.3 "$zenfox/"
        install -m 0755 /work/src/mali_termux_wsi/build/libOpenCL.so.1 "$zenfox_opencl/"
        install -m 0755 /work/src/mali_termux_wsi/build/libOpenVG.so.1 "$zenfox/"
        install -d "$prefix/share/zenfox/bc_shaders"
        install -m 0644 /work/src/mali_termux_wsi/API/Vulkan/bc_shaders/*.spv \
            "$prefix/share/zenfox/bc_shaders/"

        ln -s libvulkan.so.1 "$zenfox/libvulkan.so"
        ln -s libgbm.so.1 "$zenfox/libgbm.so"
        ln -s libdrm.so.2 "$zenfox_drm/libdrm.so"
        ln -s libOpenCL.so.1 "$zenfox_opencl/libOpenCL.so"
        ln -s libGLESv2.so.2 "$zenfox/libGLESv2.so"
        ln -s libGLESv2.so.2 "$zenfox/libGLESv3.so"
        ln -s libGLESv2.so.2 "$zenfox/libGLESv3.so.3"
        ln -s libGLESv1_CM.so.1 "$zenfox/libGLESv1_CM.so"
        ln -s libEGL.so.1 "$zenfox/libEGL.so"
        ln -s libGL.so.1 "$zenfox/libGL.so"
        ln -s libGL.so.1 "$zenfox/libGLX.so"
        ln -s libGL.so.1 "$zenfox/libGLX.so.0"
        ln -s libGLU.so.1 "$zenfox/libGLU.so"
        ln -s libglut.so.3 "$zenfox/libglut.so"
        ln -s libglfw.so.3 "$zenfox/libglfw.so"
        ln -s libOpenVG.so.1 "$zenfox/libOpenVG.so"

        loader_symbols=$(nm -D --defined-only "$zenfox/libvulkan.so.1" |
            awk "{ print \$3 }" | sed "s/@.*//")
        for symbol in vkCreateInstance vkGetInstanceProcAddr vkCreateXcbSurfaceKHR; do
            if ! grep -Fxq "$symbol" <<<"$loader_symbols"; then
                printf "build: ZenFox loader is missing %s\n" "$symbol" >&2
                exit 1
            fi
        done

        install -d "$prefix/share/doc/proot-sphal" \
            "$prefix/share/licenses/proot-sphal/libhybris"
        install -m 0644 /repo/THIRD_PARTY_NOTICES.md \
            "$prefix/share/doc/proot-sphal/THIRD_PARTY_NOTICES.md"
        install -m 0644 /repo/build/source-lock.json \
            "$prefix/share/doc/proot-sphal/source-lock.json"
        install -m 0644 /repo/LICENSE \
            "$prefix/share/licenses/proot-sphal/proot-sphal.LICENSE"
        install -m 0644 /work/src/mali_termux_wsi/LICENSE \
            "$prefix/share/licenses/proot-sphal/Mali_Termux-WSI.LICENSE"
        install -m 0644 /work/src/vulkan_headers/LICENSE.md \
            "$prefix/share/licenses/proot-sphal/Vulkan-Headers.LICENSE"
        install -m 0644 /work/src/mali_termux_wsi/src/libtess2/LICENSE.txt \
            "$prefix/share/licenses/proot-sphal/libtess2.LICENSE"
        install -m 0644 /work/src/mali_termux_wsi/src/bcdec/LICENSE \
            "$prefix/share/licenses/proot-sphal/bcdec.LICENSE"
        install -m 0644 /work/src/mali_termux_wsi/src/glfw/LICENSE.md \
            "$prefix/share/licenses/proot-sphal/GLFW.LICENSE"
        install -m 0644 /work/src/spirv_cross/LICENSE \
            "$prefix/share/licenses/proot-sphal/SPIRV-Cross.LICENSE"
        install -m 0644 /work/src/libhybris/LICENSE.* \
            "$prefix/share/licenses/proot-sphal/libhybris/"

        install -d "$prefix/libexec"
        cc -std=c11 -O2 -g0 -ffile-prefix-map=/work=. \
            -I/work/src/vulkan_headers/include \
            /repo/probes/vulkan-thread-lifecycle.c \
            -L"$zenfox" -lvulkan -ldl -pthread \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/vulkan-thread-lifecycle"
        cc -std=c11 -O2 -g0 -ffile-prefix-map=/work=. \
            -I/work/src/vulkan_headers/include \
            /repo/probes/vulkan-xcb-present.c \
            -L"$zenfox" -lvulkan -lxcb \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/vulkan-xcb-present"
        cc -std=c11 -O2 -g0 -Wall -Wextra -Werror -ffile-prefix-map=/work=. \
            /repo/probes/opencl-baseline.c \
            -L"$zenfox" -lOpenCL -ldl -pthread \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/opencl-baseline"
        cc -std=c11 -D_GNU_SOURCE -O2 -g0 -Wall -Wextra -Werror \
            -ffile-prefix-map=/work=. /repo/probes/gbm-egl-lifecycle.c \
            -L"$zenfox" -lgbm -lEGL -lGLESv2 -ldl \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/gbm-egl-lifecycle"
        cc -std=c11 -D_GNU_SOURCE -O2 -g0 -Wall -Wextra -Werror \
            -ffile-prefix-map=/work=. /repo/probes/egl-gles-versions.c \
            -L"$zenfox" -lEGL -lGLESv2 -ldl \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/egl-gles-versions"
        cc -std=c11 -D_GNU_SOURCE -O2 -g0 -Wall -Wextra -Werror \
            -ffile-prefix-map=/work=. /repo/probes/glu-glut-visible.c \
            -L"$zenfox" -lglut -lGLU -lGL -lEGL -ldl -lm \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/glu-glut-visible"
        cc -std=c11 -O2 -g0 -Wall -Wextra -Werror \
            -ffile-prefix-map=/work=. /repo/probes/glx-core-draw.c \
            -L"$zenfox" -lGL -lEGL -lX11 \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/glx-core-draw"
        cc -std=c11 -O2 -g0 -Wall -Wextra -Werror \
            -ffile-prefix-map=/work=. /repo/probes/glx-compat-draw.c \
            -L"$zenfox" -lGL -lEGL -lX11 \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/glx-compat-draw"
        cc -std=c11 -D_GNU_SOURCE -O2 -g0 -Wall -Wextra -Werror \
            -ffile-prefix-map=/work=. \
            -I/work/src/mali_termux_wsi/src/glfw /repo/probes/glfw-visible.c \
            -L"$zenfox" -lglfw -lGL -lEGL -lxcb -ldl \
            -Wl,-rpath,'\''$ORIGIN/../lib/zenfox'\'' -Wl,-z,noexecstack \
            -o "$prefix/libexec/glfw-visible"

        cc -std=c11 -O2 -g0 -Wall -Wextra -Werror \
            -DCL_SHIM_TEST -DSHIM_GLIBC \
            -I/work/src/mali_termux_wsi/API/CL/Include \
            -I/work/src/mali_termux_wsi/API/EGL/Include \
            -I/work/src/mali_termux_wsi/API/Vulkan/Include \
            /work/src/mali_termux_wsi/API/CL/Scripts/libOpenCL_shim.c \
            /repo/probes/opencl-resolver-contract.c \
            -ldl -o /work/opencl-resolver-contract
        /work/opencl-resolver-contract

        declare -A sonames=(
            [libvulkan.so.1]=libvulkan.so.1
            [libgbm.so.1]=libgbm.so.1
            [libGLESv2.so.2]=libGLESv2.so.2
            [libGLESv1_CM.so.1]=libGLESv1_CM.so.1
            [libEGL.so.1]=libEGL.so.1
            [libGL.so.1]=libGL.so.1
            [libGLU.so.1]=libGLU.so.1
            [libglut.so.3]=libglut.so.3
            [libglfw.so.3]=libglfw.so.3
            [libOpenCL.so.1]=libOpenCL.so.1
            [libOpenVG.so.1]=libOpenVG.so.1
        )
        for file in "${!sonames[@]}"; do
            elf=$zenfox/$file
            [ "$file" = libOpenCL.so.1 ] && elf=$zenfox_opencl/$file
            readelf -h "$elf" | grep -Eq "Machine:.*AArch64"
            readelf -dW "$elf" | grep -Fq "Library soname: [${sonames[$file]}]"
            ! readelf -dW "$elf" | grep -Fq "Shared library: [libnativewindow.so]"
        done

        diff -u \
            <(sed -n "s/^X(\(cl[A-Za-z0-9_]*\))$/\1/p" \
                /work/src/mali_termux_wsi/API/CL/Include/cl_list.h | sort) \
            <(nm -D --defined-only --with-symbol-versions \
                "$zenfox_opencl/libOpenCL.so.1" | \
                awk "\$3 ~ /^cl/ { sub(/@@OPENCL_1.0$/, \"\", \$3); print \$3 }" | sort)
        opencl_count=$(nm -D --defined-only --with-symbol-versions \
            "$zenfox_opencl/libOpenCL.so.1" | awk "\$3 ~ /^cl/ { print \$3 }" | wc -l)
        [[ $opencl_count -eq 66 ]]
        ! nm -D --defined-only --with-symbol-versions \
            "$zenfox_opencl/libOpenCL.so.1" | awk "\$3 ~ /^cl/ { print \$3 }" | \
            grep -Ev "@@OPENCL_1.0$"

        for forbidden in ahb_drv_video.so; do
            [[ ! -e $zenfox/$forbidden ]] || {
                printf "forbidden experimental artifact staged: %s\n" "$forbidden" >&2
                exit 1
            }
        done
        while IFS= read -r -d "" link; do
            target=$(readlink "$link")
            [[ $target != /* && $target != */* ]] || {
                printf "non-relative ZenFox symlink: %s -> %s\n" "$link" "$target" >&2
                exit 1
            }
        done < <(find "$zenfox" -type l -print0)

        while IFS= read -r -d "" candidate; do
            readelf -h "$candidate" >/dev/null 2>&1 || continue
            dynamic=$(readelf -dW "$candidate")
            while IFS= read -r line; do
                [[ $line =~ \((RPATH|RUNPATH)\).*\[(.*)\] ]] || continue
                path=${BASH_REMATCH[2]}
                case "$path" in
                    ""|'\''$ORIGIN/..'\''|'\''$ORIGIN/../lib/zenfox'\'') ;;
                    *) printf "non-relocatable runtime path in %s: %s\n" \
                           "$candidate" "$path" >&2; exit 1 ;;
                esac
            done <<<"$dynamic"
        done < <(find "$prefix" -type f -print0)
    '

python3 "$repo_root/packaging/verify_libhybris.py" \
    "$output/stage/opt/proot-sphal/lib/libhybris-common.so.1"

for required in \
    bin/proot-sphal-run \
    bin/proot-vulkan-x11-run \
    bin/proot-wayland-run \
    lib/zenfox/libvulkan.so \
    lib/zenfox/libvulkan.so.1 \
    lib/zenfox/libgbm.so.1 \
    lib/zenfox-drm/libdrm.so \
    lib/zenfox-drm/libdrm.so.2 \
    lib/zenfox/libGLESv2.so.2 \
    lib/zenfox/libGLESv1_CM.so.1 \
    lib/zenfox/libEGL.so.1 \
    lib/zenfox/libGL.so.1 \
    lib/zenfox/libGLU.so.1 \
    lib/zenfox/libglut.so.3 \
    lib/zenfox/libglfw.so.3 \
    lib/zenfox-opencl/libOpenCL.so \
    lib/zenfox-opencl/libOpenCL.so.1 \
    lib/zenfox/libOpenVG.so.1 \
    share/zenfox/bc_shaders/bc1_dec.spv \
    share/zenfox/bc_shaders/bc7_enc.spv \
    libexec/vulkan-thread-lifecycle \
    libexec/vulkan-xcb-present \
    libexec/opencl-baseline \
    libexec/gbm-egl-lifecycle \
    libexec/egl-gles-versions \
    libexec/glu-glut-visible \
    libexec/glx-core-draw \
    libexec/glx-compat-draw \
    libexec/glfw-visible \
    share/doc/proot-sphal/THIRD_PARTY_NOTICES.md \
    share/doc/proot-sphal/source-lock.json \
    share/licenses/proot-sphal/proot-sphal.LICENSE \
    share/licenses/proot-sphal/Mali_Termux-WSI.LICENSE \
    share/licenses/proot-sphal/Vulkan-Headers.LICENSE; do
    [[ -e $output/stage/opt/proot-sphal/$required ]] || {
        printf 'build: missing output: %s\n' "$required" >&2
        exit 3
    }
done

printf 'PASS complete package staged at %s\n' \
    "$output/stage/opt/proot-sphal"

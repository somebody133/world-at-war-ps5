#!/usr/bin/env bash
# Builds the test title (main.cpp) into OUT/PPSA99240/, a homebrew folder.
#
#   PS5_VULKAN_DIR=<PS5_Vulkan> VULKAN_HEADERS=<folder with vulkan/> tests/ps5/title/build.sh OUT
#
# PS5_Vulkan has to have been built: its payload SDK, tools/build-radv.sh
# release, tools/rebuild-libc.sh and build/host/ps5-native-tool. The link is its
# recipe (tools/radv-link.sh), as PS5_VulkanTemplate's link-title.sh runs it.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../../.." && pwd)
out=$(mkdir -p "$1" && cd -- "$1" && pwd)
vulkan=${PS5_VULKAN_DIR:?} headers=${VULKAN_HEADERS:?}
sdk=$vulkan/.deps/native/ps5-payload-sdk
archive=$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a
tool=$vulkan/build/host/ps5-native-tool
native=$vulkan/tooling/native
work=$out/work
app=$out/PPSA99240
mkdir -p "$work" "$app/sce_sys" "$app/sce_module"
cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" -fPIC -O2 "$@"; }

flags=(-std=c++20 -Wall -march=znver2 -fno-omit-frame-pointer -DMW2_PS5=1 -DMW2_HAVE_VULKAN=1 -DWAW_TITLE=1
    -I "$root" -I "$root/config/abi/waw" -I "$headers")
objects=()
for source in tests/ps5/title/{main,checks,picture}.cpp runtime/ps5/{memory,input,audio,display,process}.cpp \
        runtime/guest_memory.cpp runtime/gpu/memory_watch.cpp; do
    object=$work/$(basename "$(dirname "$source")")-$(basename "$source" .cpp).o
    cc "${flags[@]}" -c "$root/$source" -o "$object" &
    objects+=("$object")
done
for job in $(jobs -p); do wait "$job"; done
cc -std=c++20 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$work/app_crt.o"
for pair in libSceAgc:agc_canary_link_stub libSceAgcDriver:agc_driver_canary_link_stub; do
    library=${pair%%:*}
    cc -std=c11 -c "$vulkan/vendor/ps5/sdk/stubs/${pair##*:}.c" -o "$work/$library.o"
    "$sdk/bin/prospero-lld" --shared -soname "$library.prx" -o "$work/$library.so" "$work/$library.o"
done

# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive"
"$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
    --wrap=exit --wrap=_exit --version-script "$native/app-symbols.map" --exclude-libs=ALL \
    -e _start -o "$work/title.elf" "$work/app_crt.o" "${objects[@]}" \
    "$work/libSceAgc.so" "$work/libSceAgcDriver.so" "${radv_link_inputs[@]}" --as-needed "$sdk"/target/lib/*.so

# An import that no module a title loads exports is null when it runs.
null=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$work/title.elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "$work"/libSceAgc*.so; do
        case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$sdk/bin/llvm-nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))
[[ -z $null ]] || { echo "imports nothing exports: ${null//$'\n'/ }" >&2; exit 1; }

"$tool" link --in "$work/title.elf" --out "$work/eboot.elf" --stub-dir "$sdk/target/lib" \
    --stub "$work/libSceAgc.so" --stub "$work/libSceAgcDriver.so" \
    --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
"$tool" self --sign --in "$work/eboot.elf" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin"
(cd "$vulkan/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/"
cp "$here/param.json" "$app/sce_sys/"
cp "$here/icon0.png" "$app/sce_sys/"

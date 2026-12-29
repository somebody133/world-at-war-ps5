#!/usr/bin/env bash
# Puts the build kit together (docs/build.md): what the builder on the console
# links a player's own recompiled game with. No game, no key and no program for a PC.
#
#   PS5_VULKAN_DIR= PS5_MESA_DIR= LLVM_DIR= TITLE_WORK= tools/ps5_make_kit.sh BUILD KIT
#
# BUILD holds the two builds, waw and wawmp; TITLE_WORK is the work folder of
# tests/ps5/title/build.sh, for the start-up object and the two stub libraries.
set -euo pipefail
W=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
S=$(cd -- "${PS5_VULKAN_DIR:?}" && pwd) M=$(cd -- "${PS5_MESA_DIR:?}" && pwd)
LL=$(cd -- "${LLVM_DIR:?}/bin" && pwd) T=$(cd -- "${TITLE_WORK:?}" && pwd)
B=$(cd -- "$1" && pwd); mkdir -p "$2"; K=$(cd -- "$2" && pwd)
[[ -z $(ls -A "$K") ]] || { echo "$K is not empty" >&2; exit 1; }
sdk=$S/.deps/native/ps5-payload-sdk
export PS5_CLANG=$LL/clang PS5_PAYLOAD_SDK=$sdk LLVM_CONFIG=$LL/llvm-config
mkdir -p "$K"/{lib/stubs,src/tools,src/config,src/runtime,src/XenonRecomp/XenonUtils,src/XenonRecomp/thirdparty,app/sce_sys,app/sce_module,licenses,include}

# What the recompiled code is compiled with.
cp "$W/tools/ps5_build_game.py" "$K/build_game.py"
cp "$W/tools/genshared.py" "$K/src/tools/"
cp "$W"/config/{WAW,WAWMP}.toml "$K/src/config/"
cp "$W/config/abi/waw/generated_code.sha256" "$K/generated_code.sha256"
cp "$W/config/abi/wawmp/generated_code.sha256" "$K/generated_code_mp.sha256"
cp "$W/runtime/mmio_hook.h" "$K/src/runtime/"
cp "$W/third_party/xenonrecomp/ppc_context.h" "$K/src/XenonRecomp/XenonUtils/"
cp -r "$W/third_party/simde" "$K/src/XenonRecomp/thirdparty/"
cp -r "$sdk/target/include" "$K/include/target"

# What it is linked with. The runtime's objects as the build names them: a folder
# built in before may hold others.
library() {
    LC_ALL=C sort "$B/$1/runtime-objects.txt" | xargs "$LL/llvm-ar" rcsD "$K/lib/$2"
    "$LL/llvm-strip" -g "$K/lib/$2"
}
library waw libwaw.a
library wawmp libwawmp.a
cp "$T/app_crt.o" "$T/libSceAgc.so" "$T/libSceAgcDriver.so" "$K/lib/"
cp "$B/waw/third_party/ffmpeg-xenia/libffmpeg_xma.a" "$B/waw/_deps/opus-build/libopus.a" "$K/lib/"
cp "$S/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a" "$K/lib/libradv.a"
"$LL/llvm-strip" -g "$K"/lib/{libffmpeg_xma,libopus,libradv}.a
cp "$sdk"/target/lib/{libc++,libc++abi,libunwind,libps5platform,libpthread,libdl}.a "$K/lib/"
cp "$("$LL/clang" --print-resource-dir)/lib/linux/libclang_rt.builtins-x86_64.a" "$K/lib/"
cp "$sdk"/target/lib/*.so "$K/lib/stubs/"
# libSceAudioIn, which the SDK has no stub for (the microphone).
stub=$(mktemp -d)
sh "$S/tooling/prospero-clang18" -std=c11 -O2 -fPIC -c "$W/tests/ps5/title/audio_in_stub.c" -o "$stub/stub.o"
"$sdk/bin/prospero-lld" --shared -soname libSceAudioIn.prx -o "$K/lib/stubs/libSceAudioIn.so" "$stub/stub.o"
rm -r "$stub"

# How it is linked: PS5_Vulkan's own recipe, with the runtime's wraps.
cp "$S/tooling/psbc/ps5-pie-unwind.ld" "$S"/tooling/native/*.ld "$S/tooling/native/app-symbols.map" "$K/lib/"
# shellcheck source=/dev/null
source "$S/tools/radv-link.sh"
radv_link_recipe "$S" "$sdk" "$K/lib/libradv.a"
sed 's/^};$/        isatty;\n        pathconf;\n};/' "$S/build/radv-platform-local.map" > "$K/lib/platform-local.map"
{
    printf '%s\n' "-m elf_x86_64" "-pie" "--eh-frame-hdr" "-z max-page-size=0x4000" "-mllvm -emulated-tls" \
        "--wrap=sceVideoOutOpen" "-T lib/ps5-pie-unwind.ld" "-L lib -L lib/stubs"
    skip=
    for flag in "${radv_link_flags[@]}"; do
        if [[ -n $skip ]]; then skip=; continue; fi
        [[ $flag == --version-script ]] && { skip=1; continue; }
        echo "$flag"
    done
    printf '%s\n' "--version-script lib/platform-local.map" "--version-script lib/app-symbols.map" \
        "--defsym=isatty=waw_isatty" "--defsym=pathconf=waw_pathconf" \
        "--wrap=exit --wrap=_exit --exclude-libs=ALL -e _start -o out/title.elf" \
        "lib/app_crt.o --whole-archive lib/libwaw.a --no-whole-archive" "@out/objects.rsp" \
        "lib/libffmpeg_xma.a lib/libopus.a lib/libSceAgc.so lib/libSceAgcDriver.so --whole-archive lib/libradv.a --no-whole-archive" \
        "--start-group lib/libc++.a lib/libc++abi.a lib/libunwind.a lib/libclang_rt.builtins-x86_64.a lib/libps5platform.a --end-group --as-needed"
    (cd "$K" && ls lib/stubs/*.so)
    echo "--hash-style=gnu"
} > "$K/lib/link.rsp"

# The title's own folder, and everybody's licences.
cp "$S/runtime/libc.prx" "$K/app/sce_module/"
cp "$W/tests/ps5/title/icon0.png" "$K/app/sce_sys/"
sed 's/PPSA99240/PPSA99241/g; s/99240/99241/; s/WAWPORTTEST00000/WAWPORTGAME00000/; s/"Port Test"/"World at War"/; s/"attribute3": 0,/"attribute3": 524352,/' \
    "$W/tests/ps5/title/param.json" > "$K/app/sce_sys/param.json"
cp "$W/docs/kit-licences.txt" "$K/licenses/README.txt"
cp "$W/LICENSE" "$K/licenses/GPL-3.0.txt"
cp "$W/NOTICE" "$K/licenses/NOTICE.txt"
cp "$W/third_party/fonts/OFL.txt" "$K/licenses/Barlow-OFL.txt"
cp "$W/third_party/framegen/amd/LICENSE.txt" "$K/licenses/AMD-FidelityFX.txt"
cp "$W/third_party/libmspack/COPYING.LIB" "$K/licenses/libmspack-LGPL-2.1.txt"
cp "$W/third_party/xenonrecomp/LICENSE.md" "$K/licenses/XenonRecomp-MIT.txt"
cp "$W/third_party/simde/COPYING" "$K/licenses/SIMDe-MIT.txt"
opus=$(sed -n 's/^Opus_SOURCE_DIR:STATIC=//p' "$B/waw/CMakeCache.txt")
cp "$opus/COPYING" "$K/licenses/Opus-BSD.txt"
cp -r "$M/licenses" "$K/licenses/mesa"
echo "$K: $(find "$K" -type f | wc -l) files, $(du -sh "$K" | cut -f1)"

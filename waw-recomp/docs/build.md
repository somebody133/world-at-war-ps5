# Building the kit

The kit holds everything of the title that is the same for every player: the runtime of both programs, the graphics
driver, the C++ library, and the list of what goes into the link. The builder on the console adds the player's own game.
These are the steps version 1.0 (kit v39) was made with, on Ubuntu 24.04, x86-64. No step needs the game.

## What is needed

| what | which |
|---|---|
| clang, lld and the LLVM tools | 22.1.8 (conda-forge's `clangdev`, `lld`, `llvm-tools` and `compiler-rt` were used), here `/opt/clang22` |
| clang | 18.1.3, Ubuntu's: the SDK's wrapper compiles the platform layer, zlib and the libc shim with it |
| CMake, Ninja, Python, git, zip, a host C++ compiler | Ubuntu's |
| [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan) | `7f492b4c6f67a4e8c8c67a4272cfeef22abea9cc`, with `patches/PS5_Vulkan-7f492b4-sdk-revision.patch` |
| [PS5_Mesa](https://github.com/mihawk-99/PS5_Mesa) | `1ba9874f478657ccf6da72ce55f0260164cc0bd0` |
| [PS5_PayloadSDK](https://github.com/mihawk-99/PS5_PayloadSDK) | `88d6e41ec7ee7e76d871ff14cd78b5cc4c8e5989` (the payload SDK v0.42 and a platform layer) |

| [PS5_VulkanTemplate](https://github.com/mihawk-99/PS5_VulkanTemplate) | `91179df760df1e6c6f2d4d172bc435319d79ff3c`, for Vulkan's headers alone (`external/`, version 1.4.355) |

The four are cloned side by side. The patch is one line: PS5_Vulkan's setup names an older revision of the SDK, and
this names the one above. Nothing else of theirs is changed. CMake fetches FFmpeg (`d980192e...`) and Opus (1.5.2) by
itself and checks their SHA-256.

libc++, libc++abi and libunwind come ready made inside the payload SDK v0.42 and are used as they are. The paths left in
them name LLVM 18.1.8 as their source (`llvm-project-18.1.8.src`), compiled by "Ubuntu clang version 22.1.2". The SDK's
repository, <https://github.com/ps5-payload-dev/sdk>, has the script that builds them, and LLVM's source is at
<https://github.com/llvm/llvm-project/releases/tag/llvmorg-18.1.8>. compiler-rt's builtins are LLVM
22.1.8's.

## The steps

    git -C PS5_Vulkan apply <this repository>/patches/PS5_Vulkan-7f492b4-sdk-revision.patch
    cd PS5_Vulkan
    tools/setup-native-dependencies.sh      # the SDK and zlib, into .deps/native
    tools/build-radv.sh release             # the driver
    tools/rebuild-libc.sh                   # runtime/libc.prx
    # The tool that signs the port test below; the kit itself has no use for it.
    mkdir -p build/host
    clang++-18 -std=c++20 -O2 -I .deps/native/zlib/root/usr/include tooling/native/{native_app_builder,self_container,elf_object,sce_module_writer}.cpp \
        $(find .deps/native/zlib/root -name libz.a) -o build/host/ps5-native-tool
    cd ..

    export LLVM_CONFIG=/opt/clang22/bin/llvm-config PATH=/opt/clang22/bin:$PATH
    cd <this repository>
    export PS5_CLANG=/opt/clang22/bin/clang
    PS5_VULKAN_DIR=../PS5_Vulkan VULKAN_HEADERS=$PWD/../PS5_VulkanTemplate/external tests/ps5/title/build.sh /tmp/title
    for title in waw wawmp; do
        cmake -S . -B build/$title -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_TOOLCHAIN_FILE=$PWD/../PS5_Vulkan/.deps/native/ps5-payload-sdk/toolchain/prospero.cmake \
            -DMW2_TITLE=$title -DMW2_PS5_BUILD=v39 \
            -DMW2_PS5_VULKAN_HEADERS=$PWD/../PS5_VulkanTemplate/external -DMW2_PS5_STB=$PWD/../PS5_Mesa/src/imgui
        ninja -C build/$title mw2-runtime
    done
    PS5_VULKAN_DIR=../PS5_Vulkan PS5_MESA_DIR=../PS5_Mesa LLVM_DIR=/opt/clang22 TITLE_WORK=/tmp/title/work \
        tools/ps5_make_kit.sh build PS5Kit

`LLVM_CONFIG` has to be set for `ninja` too, not only for `cmake`: without it the SDK's wrapper takes the clang 18 it
finds, says nothing, and the code comes out different.

The checks, which run on the PC with made-up data:

    cmake -S . -B build-tests -G Ninja && ninja -C build-tests && ctest --test-dir build-tests

## What becomes of the kit

The builder's `make_kit.py` lays it out for the console, where clang compiles the recompiled code with the flags in
`tools/ps5_build_game.py` (`build_game.py` in the kit) and lld links it as `lib/link.rsp` says. `config/*.toml` is what the
recompiler reads, and `config/abi/*/generated_code.sha256` is how the code it makes is known to be the code this was
tested with. The switch tables those files name are made on the console from the player's copy, and are not stored here.

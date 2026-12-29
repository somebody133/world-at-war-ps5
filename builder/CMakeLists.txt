# The builder's core. Two ways to build it:
#   on a PC, as the command port-builder (LLVM_DIR: LLVM 21.1.8 with clang; LLD_LIB: lld with patches/ps5_llvm-lld-memory-files.patch)
#   for the PS5, as the library core (CMAKE_TOOLCHAIN_FILE: the payload SDK's prospero.cmake), which the title links
cmake_minimum_required(VERSION 3.20)
project(port-builder C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(BUILD_SHARED_LIBS OFF)
set(XENON_RECOMP "" CACHE PATH "XenonRecomp with waw-recomp's patch, patches/xenonrecomp-in-memory.patch and patches/xenonrecomp-decrypted-only.py")
set(LLVM_ROOT "" CACHE PATH "LLVM 21.1.8: include/ and lib/")
set(LLVM_EXTRA_INCLUDES "" CACHE STRING "more include folders (an LLVM build tree has four)")
set(LLD_ROOT "" CACHE PATH "the patched lld's source folder")
set(HOST_LIBS z zstd xml2 CACHE STRING "what the LLVM there was built with")
set(LLD_LIB "" CACHE PATH "the folder of its liblldELF.a and liblldCommon.a")

set(THIRDPARTY_ROOT ${XENON_RECOMP}/thirdparty)
add_subdirectory(${THIRDPARTY_ROOT} xenon-thirdparty EXCLUDE_FROM_ALL)
add_subdirectory(${XENON_RECOMP}/XenonUtils xenon-utils EXCLUDE_FROM_ALL)
add_library(xenon STATIC
    ${XENON_RECOMP}/XenonAnalyse/function.cpp ${XENON_RECOMP}/XenonAnalyse/main.cpp
    ${XENON_RECOMP}/XenonRecomp/recompiler.cpp ${XENON_RECOMP}/XenonRecomp/recompiler_config.cpp
    ${XENON_RECOMP}/XenonRecomp/register_flow.cpp)
target_compile_definitions(xenon PRIVATE XENON_ANALYSE_LIBRARY XENON_RECOMP_USE_ALIAS)
target_compile_options(xenon PRIVATE -w "SHELL:$<$<COMPILE_LANGUAGE:CXX>:-include pch.h>")     # as its own build has it precompiled
target_include_directories(xenon PUBLIC ${XENON_RECOMP}/XenonAnalyse ${XENON_RECOMP}/XenonRecomp ${XENON_RECOMP}/XenonUtils)
target_link_libraries(xenon PUBLIC XenonUtils fmt::fmt tomlplusplus::tomlplusplus xxHash::xxhash)

add_library(ps5link STATIC vendor/ps5link/module.c vendor/ps5link/self.c vendor/ps5link/sha1.c vendor/ps5link/sha256.c)
target_compile_definitions(ps5link PRIVATE _GNU_SOURCE)

add_library(toolchain STATIC vendor/ps5build/compile.cpp vendor/ps5build/link.cpp)
target_include_directories(toolchain PRIVATE ${LLD_ROOT}/include ${LLVM_ROOT}/include ${LLVM_EXTRA_INCLUDES})   # the patched lld first
target_compile_options(toolchain PRIVATE -std=c++17 -fno-rtti -fno-exceptions)

set(XBOX360 systems/xbox360/disc.cpp systems/xbox360/folder.cpp systems/xbox360/generate.cpp systems/xbox360/shared_header.cpp systems/xbox360/switch_tables.cpp systems/xbox360/xbox360.cpp)
add_library(core STATIC core/build.cpp core/recipe.cpp core/system.cpp systems/systems.cpp ${XBOX360})
target_link_libraries(core PUBLIC xenon ps5link toolchain)
set_source_files_properties(systems/xbox360/generate.cpp PROPERTIES COMPILE_OPTIONS -w)
target_compile_options(core PRIVATE -Wall -Wextra)

if(CMAKE_CROSSCOMPILING)
    # What tools/make_title.py links with the libraries above, clang's, lld's and the kit's into eboot.bin.
    set(WAW_RECOMP "" CACHE PATH "waw-recomp with the PS5 port's patch: runtime/ps5/")
    set(VULKAN_HEADERS "" CACHE PATH "the folder with vulkan/")
    add_library(title STATIC title/main.cpp title/screens.cpp title/pen.cpp ${WAW_RECOMP}/runtime/ps5/display.cpp ${WAW_RECOMP}/runtime/ps5/input.cpp)
    target_include_directories(title PRIVATE ${WAW_RECOMP} ${WAW_RECOMP}/config/abi/waw ${VULKAN_HEADERS})
    target_compile_definitions(title PRIVATE MW2_PS5=1 MW2_HAVE_VULKAN=1 WAW_TITLE=1)
    target_compile_options(title PRIVATE -Wall -fno-omit-frame-pointer)
    add_library(gaps STATIC title/gaps.c vendor/ps5build/hooks.c vendor/clang_bench_stubs.c)
else()
    find_package(Threads REQUIRED)
    file(GLOB CLANG_LIBS ${LLVM_ROOT}/lib/libclang[A-Z]*.a)
    list(FILTER CLANG_LIBS EXCLUDE REGEX "clangd|clangTidy|clangDaemon|clangInclude|clangDoc|clangMove|clangQuery|clangReorder|clangChange|clangApply")
    file(GLOB LLVM_LIBS ${LLVM_ROOT}/lib/libLLVM*.a ${LLVM_ROOT}/lib/libPolly*.a)
    add_executable(port-builder tools/main.cpp)
    target_link_libraries(port-builder PRIVATE core -Wl,--start-group ${LLD_LIB}/liblldELF.a ${LLD_LIB}/liblldCommon.a
        ${CLANG_LIBS} ${LLVM_LIBS} -Wl,--end-group ${HOST_LIBS} Threads::Threads dl m)
    get_target_property(BUILDER_LIBS port-builder LINK_LIBRARIES)
    add_executable(screens-test tests/screens_test.cpp title/screens.cpp title/pen.cpp)
    target_link_libraries(screens-test PRIVATE ${BUILDER_LIBS})
    if(WAW_RECOMP AND VULKAN_HEADERS)
        add_executable(title-on-pc tests/title_on_pc.cpp title/main.cpp title/screens.cpp title/pen.cpp)
        target_include_directories(title-on-pc PRIVATE ${WAW_RECOMP} ${VULKAN_HEADERS})
        target_compile_definitions(title-on-pc PRIVATE MW2_PS5=1 MW2_HAVE_VULKAN=1 WAW_TITLE=1 BUILDER_FOLDER="${CMAKE_BINARY_DIR}/title-on-pc-folder")
        target_link_libraries(title-on-pc PRIVATE ${BUILDER_LIBS})
    endif()
    add_executable(other-system tests/other_system.cpp)
    target_link_libraries(other-system PRIVATE ${BUILDER_LIBS})
    add_executable(generate-only tests/generate_only.cpp)
    target_link_libraries(generate-only PRIVATE xenon ps5link)
    target_sources(generate-only PRIVATE core/recipe.cpp core/system.cpp systems/systems.cpp ${XBOX360})
endif()

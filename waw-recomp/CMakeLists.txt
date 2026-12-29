# World at War for PS5: the runtime the recompiled game runs on.
#
# Two builds come out of this tree, and neither needs the game:
#   - the runtime's objects for the console, for the campaign (waw) or the
#     multiplayer (wawmp), with the payload SDK's toolchain file: docs/ps5.md
#   - the checks, on a PC:  cmake -S . -B build-tests && ctest --test-dir build-tests
cmake_minimum_required(VERSION 3.20)
project(waw-ps5 C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# The payload SDK's toolchain file sets PROSPERO.
if(NOT PROSPERO)
    enable_testing()
    add_subdirectory(tests)
    return()
endif()

set(MW2_TITLE "waw" CACHE STRING "Which program: waw (the campaign and Nazi Zombies) or wawmp (the multiplayer)")
set(MW2_X86_LEVEL "znver2" CACHE STRING "The -march the runtime is compiled for")
set(MW2_RELEASE_TAG "" CACHE STRING "The release this build is published as; copies of one release play together")
option(MW2_DIAGNOSTICS "Build the traces, dumps and statistics (runtime/diagnostics.h)" OFF)

add_compile_definitions(MW3_TITLE=1 WAW_TITLE=1)
if(MW2_TITLE STREQUAL "wawmp")
    add_compile_definitions(WAW_TITLE_MP=1)
elseif(NOT MW2_TITLE STREQUAL "waw")
    message(FATAL_ERROR "MW2_TITLE must be waw or wawmp, not '${MW2_TITLE}'")
endif()

# Headers that stand in for the game's recompiled code: MW2_INTERFACE_DIR.
include(cmake/game_interface.cmake)

file(GLOB RUNTIME_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/runtime/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/apu/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/gpu/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/install/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/kernel/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/online/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/ps5/*.cpp"
     "${CMAKE_SOURCE_DIR}/runtime/voice/*.cpp")
# The reader of the game's folder and of a disc's image (runtime/kernel/volume.h).
list(APPEND RUNTIME_SOURCES "${CMAKE_SOURCE_DIR}/launcher/disc.cpp")

# What this build's shaders come out as (runtime/gpu/vulkan/shader_build.h): a
# SHA-256 of the sources that decide it. The compiled pipelines a player's copy
# keeps are for one of these, and are made again when it changes.
file(GLOB shader_inputs RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/shader_translator.*"
     "${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/spirv.*"
     "${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/bindings.h"
     "${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/xenos_ucode.h"
     "${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/shader_build.*"
     "${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/pipeline.*")
list(SORT shader_inputs)
set(shader_text "")
foreach(input ${shader_inputs})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${input}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${input}" input_hash)
    string(APPEND shader_text "${input} ${input_hash}\n")
endforeach()
string(SHA256 shader_build "${shader_text}")
set_source_files_properties("${CMAKE_SOURCE_DIR}/runtime/gpu/vulkan/shader_build.cpp" PROPERTIES
    COMPILE_DEFINITIONS "MW2_SHADER_BUILD=\"${shader_build}\"")
set_source_files_properties("${CMAKE_SOURCE_DIR}/runtime/version.cpp" PROPERTIES
    COMPILE_DEFINITIONS "MW2_RELEASE_TAG=\"${MW2_RELEASE_TAG}\"")

# Objects are all this makes: the title is linked where the game's own code is
# compiled, which is on the player's console.
add_executable(mw2 EXCLUDE_FROM_ALL ${RUNTIME_SOURCES} "${MW2_INTERFACE_DIR}/stubs_generated.cpp")
target_compile_options(mw2 PRIVATE "-march=${MW2_X86_LEVEL}" "-ffile-prefix-map=${CMAKE_SOURCE_DIR}/=")
target_include_directories(mw2 PRIVATE "${CMAKE_SOURCE_DIR}/runtime" "${CMAKE_BINARY_DIR}/generated"
    "${MW2_INTERFACE_DIR}" "${CMAKE_SOURCE_DIR}/third_party/simde" "${CMAKE_SOURCE_DIR}/third_party/simde/simde")

# The disc's two executables, known by their SHA-256: a build runs only the ones
# its game's code was recompiled from (runtime/install/install.cpp).
set(sha_waw "a2ab3112c97c6e41203e557cef8f30fe4e58aeee3dc77e6804a7426013a53954")
set(sha_wawmp "d0559721e86aabb9ca38720504719d36b4873827960a7efb0e87cc562d6abce9")
target_compile_definitions(mw2 PRIVATE
    MW2_DIAGNOSTICS=$<BOOL:${MW2_DIAGNOSTICS}> MW2_HAVE_VULKAN=1 MW2_TRACE_INDIRECT=1
    MW2_XEX_SHA256_SP="${sha_waw}" MW2_XEX_SHA256_MP="${sha_wawmp}"
    MW2_DISC_SHA256_SP="${sha_waw}" MW2_DISC_SHA256_MP="${sha_wawmp}")

# What Find Match offers: our own list of modes, as bytes.
set(playlists_path "${CMAKE_SOURCE_DIR}/relay/playlists_waw.info")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${playlists_path}")
file(READ "${playlists_path}" playlists_hex HEX)
string(LENGTH "${playlists_hex}" playlists_length)
math(EXPR playlists_size "${playlists_length} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," playlists_bytes "${playlists_hex}")
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/generated/playlists_data.h" CONTENT
     "// Generated by CMake from relay/playlists_waw.info.\nstatic const unsigned char kPlaylists[] = { ${playlists_bytes} };\nstatic constexpr unsigned kPlaylistsSize = ${playlists_size};\n")

# The Xbox 360's sound codec.
add_subdirectory(third_party/ffmpeg-xenia)
target_link_libraries(mw2 PRIVATE ffmpeg_xma)

include(cmake/ps5.cmake)

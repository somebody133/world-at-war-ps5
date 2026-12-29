# Opus, the codec of the runtime's own voice chat (runtime/voice/). Fetched at
# configure time, as the XMA decoder is; BSD-licensed.
enable_language(C)
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(opus
    URL https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz
    URL_HASH SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1)
# SSE2, which every x86-64 has; nothing asks the processor what it is.
foreach(option OPUS_X86_MAY_HAVE_SSE4_1 OPUS_X86_MAY_HAVE_AVX2 OPUS_INSTALL_PKG_CONFIG_MODULE OPUS_INSTALL_CMAKE_CONFIG_MODULE)
    set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_MakeAvailable(opus)

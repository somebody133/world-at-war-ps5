# Third-party software

This repository is licensed under the GPL-3.0-only ([LICENSE](LICENSE)). It is a cut of
[waw-recomp](https://github.com/yassinsolim/waw-recomp) by Yassin Soliman (commit 5e45833), one of the ports that share
their code with [mw3-android](https://github.com/yassinsolim/mw3-android), and those derive from
[mw2-recompiled](https://github.com/PaulCombal/mw2-recompiled), [mw3recomp](https://github.com/the-drk/mw3recomp) and
[mw2-android](https://github.com/OpenPort-Labs/mw2-android), all GPL-3.0. What was changed: only World at War is left,
the parts for other machines are gone, and the PlayStation 5's side, playing with friends, voice chat, leaderboards,
frame generation and the debug menu were added (December 2026).

The components below keep their own licences. Those marked *fetched* are downloaded at build time.

| component | where | licence |
|---|---|---|
| [XenonRecomp](https://github.com/hedge-dev/XenonRecomp)'s header for recompiled code | `third_party/xenonrecomp/ppc_context.h` | MIT (`LICENSE.md` there) |
| [SIMDe](https://github.com/simd-everywhere/simde) | `third_party/simde/` | MIT (`COPYING` there) |
| [libmspack](https://github.com/kyz/libmspack)'s LZX decoder by Stuart Caie | `third_party/libmspack/` | LGPL-2.1 (`COPYING.LIB` there) |
| [Opus](https://opus-codec.org) 1.5.2, voice chat's codec | fetched by `cmake/opus.cmake` | BSD-3-Clause |
| FFmpeg, [has207's branch](https://github.com/has207/FFmpeg) with Xenia's XMA decoder | fetched by `third_party/ffmpeg-xenia/CMakeLists.txt`; the configuration headers and codec lists there are Xenia's | LGPL-2.1-or-later (FFmpeg); BSD-3-Clause (Xenia's files) |
| [RenderDoc](https://github.com/baldurk/renderdoc) in-application API header | `third_party/renderdoc/renderdoc_app.h` | MIT (in the file) |
| Barlow fonts | `third_party/fonts/Barlow*.ttf` | SIL OFL 1.1 (`third_party/fonts/OFL.txt`) |
| [FidelityFX Super Resolution 1.0](https://github.com/GPUOpen-Effects/FidelityFX-FSR) by Advanced Micro Devices: its RCAS sharpening filter, written out as GLSL | `runtime/gpu/vulkan/shaders/sharpen.frag` (and its SPIR-V in `sharpen_shaders.inc`) | MIT (in the file) |
| Frame generation from [PS5SX2](https://github.com/Swordpdf/PS5SX2) (commit 6c3a620) by Swordpdf: FSR3's optical flow and frame interpolation on plain Vulkan, first made for RPCS3-PS5; its shaders are those of Advanced Micro Devices' FidelityFX SDK 2.3.0 | `third_party/framegen/amd/` | GPL-3.0-or-later; the shaders MIT (`LICENSE.txt` there) |
| LSFG 3.1's chain from [PS5SX2](https://github.com/Swordpdf/PS5SX2), which took it from the [Eden](https://git.eden-emu.dev) emulator and [lsfg-vk](https://github.com/PancakeTAS/lsfg-vk) by PancakeTAS. Lossless Scaling itself is not included: its shaders are read from the player's own `Lossless.dll` | `third_party/framegen/lossless/` | GPL-3.0-or-later (in the files) |
| The Direct3D shader translator of [Longshot Oberon](https://github.com/rimidalv333/longshot-oberon) (commit 6214de8) by rimidalv333 | `third_party/framegen/lossless/dxbc_spirv.*` | GPL-3.0 |
| How the microphone and the controller's speaker are opened on a PS5, after [PS5_RetroArch](https://github.com/mihawk-99/PS5_RetroArch) | `runtime/ps5/voice.cpp` | GPL-3.0-or-later |

A finished title is linked with more, none of it stored here ([docs/build.md](docs/build.md)): RADV and Mesa's Vulkan
runtime (PS5_Mesa, MIT and the licences listed in Mesa's `licenses/`), PS5_Vulkan and PS5_PayloadSDK
(GPL-3.0-or-later), and LLVM's libc++, libc++abi, libunwind and compiler-rt (Apache-2.0 with LLVM exception).

## Game data

None. Call of Duty: World at War and its executables are Activision's; each player supplies a copy of their own, and
nothing made from it (extracted files, executables, the C++ made of them) belongs in this repository or in a release.
Not affiliated with Activision, Microsoft or Sony Interactive Entertainment.

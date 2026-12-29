This builder as a whole is under the GNU General Public License version 3 (GPL-3.0.txt), without any warranty. Its
complete source goes with every release, as separate downloads. It holds no part of any game. What it builds holds the
player's own copy of the game and must not be shared.

Its parts and their licences:
  The builder; waw-recomp by yassinsolim (github.com/yassinsolim/waw-recomp),
    commit 5e45833, cut down to World at War and changed for
    the PS5, December 2026                                    GPL-3.0-only (GPL-3.0.txt, NOTICE.txt, waw-recomp-NOTICE.txt)
  mkw-pit-stop, commit f959d56: vendor/ and the LLVM patches  MIT (mkw-pit-stop.txt)
  clang and lld 21.1.8, changed by those patches              Apache-2.0 with LLVM exceptions (LLVM.txt, LLVM-BLAKE3.txt)
  XenonRecomp ddd128bc, changed; the console's key taken out
                                                              MIT (XenonRecomp.txt)
    binutils' PowerPC disassembler                            GPL-2.0-or-later (GPL-2.0.txt), used under version 3
    libmspack                                                 LGPL-2.1 (LGPL-2.1.txt)
    fmt, toml++, SIMDe                                        MIT (fmt.txt, tomlplusplus.txt, simde.txt)
    xxHash                                                    BSD-2-Clause (xxHash.txt)
    TinySHA1                                                  ISC (TinySHA1.txt)
  PS5_Vulkan 7f492b4, PS5_PayloadSDK 88d6e41                  GPL-3.0-or-later (GPL-3.0.txt, PS5_Vulkan-NOTICE.md)
    (sce_module/libc.prx is PS5_Vulkan's own, with nothing of Sony's in it)
  payload SDK v0.42: headers and libraries, LLVM's libc++, libc++abi and libunwind 18.1.8, compiler-rt 22.1.8
                                                              GPL-3.0-or-later; Apache-2.0 with LLVM exceptions (LLVM.txt)
  RADV and Mesa's Vulkan runtime, PS5_Mesa 1ba9874            MIT and the licences in mesa/
  FFmpeg's XMA decoder                                        LGPL-2.1-or-later (LGPL-2.1.txt)
  stb_truetype by Sean Barrett                                public domain
  DejaVu fonts                                                their own free licence (DejaVu.txt)
  Opus 1.5.2 (voice chat)                                     BSD-3-Clause (Opus-BSD.txt)
  Frame generation: parts of PS5SX2 by swordpdf (github.com/Swordpdf/PS5SX2) and of Longshot Oberon by rimidalv333
    (github.com/rimidalv333/longshot-oberon), after the Eden emulator and lsfg-vk by PancakeTAS
                                                              GPL-3.0-or-later (GPL-3.0.txt)
    AMD FidelityFX optical flow and frame interpolation       MIT (AMD-FidelityFX.txt)
    Lossless Scaling is not included: it is read from the player's own Lossless.dll
  Barlow fonts                                                SIL OFL 1.1 (Barlow-OFL.txt)

Not affiliated with Activision, Treyarch, Microsoft or Sony Interactive Entertainment.

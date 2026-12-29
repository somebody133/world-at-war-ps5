# The source of World at War for PS5 1.0

- `builder/`: the builder. Its README.md says how it is put together and built.
- `waw-recomp/`: the game's runtime, github.com/yassinsolim/waw-recomp at commit 5e45833, cut down to World at War and changed for the PS5 (December 2026). `docs/build.md` says how to build it.
- `XenonRecomp/`: github.com/hedge-dev/XenonRecomp at commit ddd128bc with waw-recomp's changes and ours.

The parts we did not change are in two other downloads, `WorldAtWar-PS5-1.0-third-party-source-1.zip` and `-2.zip`: PS5_Vulkan, PS5_Mesa, PS5_PayloadSDK, the payload SDK v0.42, FFmpeg, Opus, and LLVM 18.1.8, 21.1.8 and 22.1.8. `builder/licenses/README.txt` names every part and its licence.

The Xbox 360's key was taken out, so only decrypted copies of the game work. GPL-3.0-only as a whole; the parts keep their own licences. No game code or data is included, and nothing of Lossless Scaling.

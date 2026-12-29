# On-console builder

A PS5 homebrew title that builds a recompiled game on the console, from the player's own copy. The title holds nothing
of any game. The same builder serves every port: a port brings a kit and a recipe, a console it comes from brings a
translator. World at War, from the Xbox 360, is the first.

## For a player

1. Put the title's folder in `/data/homebrew/` and the folder with your own decrypted game files in that folder or on an exFAT USB drive
   (the PS5 reads no NTFS). It is looked for nowhere else, and only the right game is offered.
2. Start it, accept the notice it always opens with, and press Cross at your copy. Triangle ("Find it myself") opens the
   same places folder by folder. It reads the game, translates its code to C++, compiles, links and signs
   it, and puts the result in the title's folder.
3. The same icon now starts the game, which plays from the folder where it is. The builder stays in the folder as
   `builder/builder.bin`. In a copy for testing (`make_kit.py --test`) that is `builder.bin` beside the game, and the game's
   debug menu then has "Build again". A public release never has it.

Only decrypted copies are taken: the builder has no console key, and says so when a copy is still encrypted. Only the
edition of the game named in `recipe.txt` is taken, by the checksum of its unpacked programs, so it doesn't matter how a
decrypted copy was packed. The translated code is checked against the
checksum of the code the port was tested with, so a build either is that code or stops.

## What still needs another device

| Step | On the PS5? |
| --- | --- |
| Reading the image, translating, compiling, linking, signing, installing | Yes, all of it |
| Building again after a change to the kit's files | In a copy for testing yes, from the game's debug menu (Options and touchpad). In a release the app's folder is copied again, or `builder/builder.bin` moved back over `eboot.bin` |
| Getting the builder's folder onto the console the first time | No: it is copied from something else, a USB drive will do |
| Unpacking the player's disc into a folder and decrypting its programs | No: a PS5 cannot read an Xbox 360 disc. It takes an Xbox 360 or a PC drive that can, and a USB drive to carry it |
| Making the builder itself, for whoever publishes a port | No: it is built once, on Linux |

## How it works

| Part | What it does |
| --- | --- |
| `core/` | What is the same for every game: the recipe, compiling on every processor and linking in memory, the console's module, installing |
| `core/system.h` | What a console's translator has to give: read a program out of the image, and turn it into C or C++ |
| `systems/xbox360/` | The Xbox 360: the disc image, then XenonAnalyse and XenonRecomp as libraries and waw-recomp's two Python steps in C++ |
| `games/world-at-war/` | `make_kit.py`: the kit the title carries (headers, libraries, compiler and linker arguments, `recipe.txt`), from the PC build kit |
| `title/` | The screens and their Vulkan and controller. The first two (`Page::Notice`, `Page::Choose`) are fixed templates: the same look and wording for every game |
| `vendor/` | From mkw-pit-stop (MIT): clang and lld called in this process, and the console's module and signature |
| `tools/make_title.py` | Links the title and lays out its folder |
| `tools/check_release.py` | Looks for anything of a game in a folder before it is released |

Nothing generated is written to the console's disk: a title writes about 2 MB a second after the first 2 GB.
The folder keeps what it had until every program is made; `eboot.bin` is replaced last.

## Another game

A game of a system that is there already (Xbox 360) needs, in `games/NAME/`, a script that makes its kit:

- `recipe.txt`: the game's name in full and `short`, its `year`, `edition`, `id` (the disc's), `companies` and `takes` (the
  time of a build), all for the first screen; its system, and for each program the file and its checksum, the runtime library, the
  output, and the system's own lines (`systems/xbox360/xbox360.cpp` lists them). `place` is where the runtime wants the
  original file, `settings` and `image-setting` how it is told where the image is.
  `files` and `bytes` say how much an unpacked copy holds besides its programs, to tell one that was cut short.
- its runtime as a library for the PS5, with the debug menu (Options and touchpad: FPS counter and 1080p, 1440p, 4K).
- its recompiler configuration, and `cc1.txt`, `link.txt` and `stubs.txt`: the compile and the link, an argument a line.

A game of another system needs that system first: a folder in `systems/` with a `System` (`core/system.h`) and its line
in `systems/systems.cpp`. The core, the screens and the tools stay as they are; `tests/other_system.cpp` holds them to
it. For the Nintendo 64 that is N64Recomp, whose output is C: the image is the cartridge's (`.z64`, `.n64`, `.v64`), and
its symbols and configuration go in the kit. It is not written yet.

## Building it

1. clang and lld 21.1.8 for the PS5: mkw-pit-stop's `tools/ps5/build_clang_ps5.py`, with the three patches in `patches/`.
2. XenonRecomp `ddd128bc` with waw-recomp's patch and `patches/xenonrecomp-in-memory.patch`, then `patches/xenonrecomp-decrypted-only.py`, which
   takes the console's key out.
3. This project with the payload SDK's `toolchain/prospero.cmake` (`CMakeLists.txt` lists the paths it wants).
4. `games/NAME/make_kit.py`, `tools/make_title.py`, `tools/check_release.py`.

Tests on a PC, with a made-up executable and no game: `tests/compare.sh` (the translation is the PC tools', byte for
byte), `port-builder` on `tests/make_sample.py`'s disc, `tests/screens_test.cpp` (the screens and a whole build)
and `tests/other_system.cpp` (a game of a system that is not the Xbox 360).
The build script for those is the same `CMakeLists.txt` without a toolchain file.

## Licence

GPL-3.0 as a whole; `licenses/README.txt` lists the parts.

# World at War for PS5, version 1.0

Builds Call of Duty: World at War (2008, Xbox 360) for your PS5, on the PS5 itself, from your own copy. No PC is needed for the build, and no game files come with it.

## Downloads
On the Releases page:
- `WorldAtWar-PS5-1.0.zip`: the builder. This is all you need to play.
- `WorldAtWar-PS5-1.0-source.zip`: our source code.
- `WorldAtWar-PS5-1.0-third-party-source-1.zip` and `-2.zip`: the source of the open-source parts we didn't change.

## What you need
- A PS5 that already runs homebrew, and about 9 GB free
- Your own copy of the game, USA / Europe disc, disc ID 17723718, as a **folder of decrypted game files**: the disc unpacked into a folder (16,732 files, 6.8 GB), with its two programs, `default.xex` and `default_mp.xex`, decrypted. An .iso, or files that are still encrypted, won't work.

## Install
1. Unzip the file and copy the `PPSA99242` folder to `/data/homebrew/` on the PS5.
2. Put your game folder in that folder, or on an exFAT USB drive.
3. Open World at War Builder, choose your copy and build. It takes about 3 minutes.
4. The same icon now starts the game. Leave the game folder where it is, because the game plays from it.

To update later, copy the new `PPSA99242` folder over the old one, open the builder and build again. Your game folder, saves and settings stay.

## Debug menu
Press Options and the touchpad together: FPS counter, screen resolution, online play, unlock everything, frame generation (needs a 120 Hz screen).

## Online play
Choose Host for friends or Join a friend. The host forwards UDP port 3074 on their router, and friends enter the host's address and password. Friends can see the host's IP address. To show the host their own address, the game asks a public address service from Google or Cloudflare.

## If something goes wrong
`waw-log.txt` in `/data/homebrew/PPSA99242/` says what happened. It leaves out names, addresses and passwords. Don't share `waw-settings.txt`: it can hold your online password.

## Please
Don't share your game files, your `Lossless.dll`, or the folder after building: it then holds the game itself. Keep a jailbroken console signed out of PSN.

## Source
This repository is the source of what we made and changed; [SOURCE.md](SOURCE.md) says what is where.

## Credits and licence
Free software under GPL-3.0, without any warranty. Built on [waw-recomp](https://github.com/yassinsolim/waw-recomp) by yassinsolim, XenonRecomp, mkw-pit-stop, PS5_Vulkan, PS5SX2, Longshot Oberon, lsfg-vk, AMD FidelityFX and others; `builder/licenses` names them all.

An unofficial fan project made using Claude AI. Not made or approved by Activision, Treyarch, Microsoft or Sony.

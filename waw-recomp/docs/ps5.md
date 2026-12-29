# The PlayStation 5 build

A homebrew title for a console that already runs homebrew. It has been played on firmware 13.60: the campaign, and the
multiplayer with bots and with a friend over the internet, at about 60 frames a second in 4K. `O_NONBLOCK` does not keep
`recvfrom` from waiting there; see runtime/kernel/net.cpp.

- `runtime/ps5/` is the console's side: guest memory on direct memory, the
  display through `VK_KHR_display`, the controllers, the sound, how a title
  starts and ends.
- `cmake/ps5.cmake` compiles the runtime with the payload SDK's toolchain file. No step of that needs the game:
  [build.md](build.md).
- `tests/ps5/title/` is a title of its own that tries `runtime/ps5/` on a
  console and shows how each part came out; `build.sh` there packages it.
- `ctest` runs the checks on x86-64 Linux.

The title itself is made on the player's own console: a builder there recompiles their decrypted copy, checks that the
code is the code `config/abi/` records, compiles it and links it with the kit.

The disc's two executables are two programs in one title: `eboot.bin`, the
campaign with Nazi Zombies, and `multiplayer.bin` (`-DMW2_TITLE=wawmp`), started
in its place when the menu asks for it (`ps5::process::StartOther`). It keeps
its pipelines in `pipelines-mp.bin`, fills the matches it hosts with seven bots
(`MW2_BOTS=7`) unless `waw-settings.txt` says otherwise. The debug menu's Online
play has three ways from the next start: a relay this console runs itself for friends
(`MW2_NETWORK=host`, `runtime/online/host_relay.h`), a friend's (`join`, at `MW2_FRIEND` with
`MW2_FRIEND_PASSWORD`), or off (`none`). No copy asks a server the player did not
type: `MW2_SERVER` is not used, and `server` and `lan`, which earlier versions had,
are off. Off, the multiplayer is on a network with nobody else (`MW2_NETWORK=lan` with
`MW2_LAN_ALONE=1`, which sends and hears nothing), as a match there ends without one. The host's router has to forward UDP port 3074 to
the console, and `MW2_HOST_PASSWORD`, made the first time, is what lets the friends in. One typed
while this console hosts holds at once, for who joins from then on. With Open router
port on (`MW2_OPEN_PORT=1`, off without it) the game asks the router for the port while it hosts
(`runtime/ps5/router.h`, UPnP) and gives it back when it goes. The menu says how that went,
whether another router stands before that one, and whether anybody's game has come through. A friend's copy that is refused
says so in the menu and in the title's own message (`runtime/online/answer.h`). The
menu's Online play page shows both to give away; the address is asked of a public
STUN server (`runtime/ps5/address.cpp`) when the player presses X on it. The player's
name is the console's for its user and cannot be chosen: `MW2_NAME` in the
settings is not used, and is taken out. Those rows and the title's own requests for text are typed on `runtime/ps5/keyboard.h`.

The title's font has a picture of each Xbox button. `runtime/ps5/buttons.h`
draws a PlayStation's over them as the font is uploaded; `MW2_XBOX_BUTTONS=1`
leaves the title's. The options' controller, its lines and a small A are redrawn whole.

On the console the title is a folder in `/data/homebrew/`. `game/` in it holds
the two decrypted programs, and `MW2_DISC_IMAGE` in the settings names the folder the rest of the disc is in. It writes `waw-log.txt`
(the eight runs before are `waw-log-1.txt`, the newest, to `waw-log-8.txt`), `pipelines.bin` and `saves/` there, and
reads `waw-settings.txt`: a line `MW2_NAME=value` for each switch. Without one it draws at `MW2_SCALE=3`.

Options and the touch pad pressed together open the debug menu
(`runtime/ps5/debug_menu.h`): the frame counter (`MW2_SHOW_FPS`), and the
resolution from the next start, 1080p (`MW2_SCALE=2`, and `MW2_PICTURE_LINES=1080` shrinks the finished picture:
it costs what 1440p does), 1440p (`MW2_SCALE=2`) or 4K (`MW2_SCALE=3`). It writes
`waw-settings.txt`. What the next start has is used once the game is closed and
opened again. "Build again" is there only with a `/app0/builder.bin`, which a
public builder does not leave. The menu has five rows with what each is set to: FPS counter, Screen
resolution, Online play, Unlock everything and Frame generation. X opens a row's page, up and
down move over its answers, X picks one and O goes back. An answer the next start brings is
asked about at once: restart now, or later. Online play's settings and voice chat's are changed
with left and right instead, and X changes none of them. It shows the
rows of the way chosen, voice chat, and `MW2_BOTS` (7, or none).

A resolution newly chosen is on trial. Eight seconds after the title's first
frame the menu asks whether to keep it, for 30 seconds. Neither answer is
picked at first, so a press by mistake is none. "Go back" starts the
title again at the last one the player kept; a start after one without a yes --
it stopped, it was black, nobody answered -- goes back too. The settings file has
`MW2_RESOLUTION_BEFORE` and `MW2_RESOLUTION_TRIED` meanwhile. The title's own
frame is always 1280x720: 1080p was a 960x540 one (`MW2_RENDER`) until a player's
game broke with it, and such a file is changed at the next start.

With `MW2_FPS_LOG=1` in `waw-settings.txt`, `waw-fps.txt` there grows with every run (`runtime/ps5/frame_log.h`): a line for
each ten seconds and each whole scene, with the build (`-DMW2_PS5_BUILD=<name>`),
the resolution and the level, to compare one build with the next.

Not done: the shader compile pass the original's launcher makes.

## Voice chat

The runtime's own (`runtime/voice/`, `runtime/ps5/voice.cpp`), not the title's: the title's
goes through a headset link of 4-bit ADPCM at 8 kHz. Off until the player turns it on, in
the debug menu under Online play > Voice chat (`MW2_VOICE`), and it holds at once.

- Speech is Opus at 48 kHz, 20 ms a frame, about 35 kbit/s to each player, in datagrams beside
  the title's. Each speaker has a buffer of 40 to 200 ms that grows when packets are late.
- Everyone in the same session with voice chat on hears everyone else, of either team. Only
  builds with this voice chat have it. It is not encrypted: a relay's owner could listen.
- The microphone is the controller's or that of a headset plugged into it, and is open only
  while somebody else in the session has voice chat on, or for the menu's Hear yourself.
  The controller's mute button silences it.
- The others come from the controller's speaker, from a headset when one is plugged in, or
  from the television (`MW2_VOICE_TV=1`). `MW2_VOICE_VOLUME` is in percent.
- The log has numbers every 15 s (captured, peaks, clipped, sent, late, rebuilt), never sound.

`libSceAudioIn` has no stub in the SDK; `tests/ps5/title/audio_in_stub.c` makes one for the link.

Find Match offers `relay/playlists_waw.info`: the disc's eight modes and four
hardcore ones, each with its picture and its own leaderboards. Bots only hunt:
they plant, capture and carry nothing, so Domination has a time limit here
(`scr_dom_timelimit`), and the others end by their own.

Frame generation has the screen refresh at 119.88 Hz. That needs `attribute3`
0x80040 in the title's param.json. The driver switches the output wherever that
is declared and never puts it back, so without frame generation it is not shown
the file, and `ps5::display::Restore` puts 59.94 Hz back before the title ends
or changes program (the link's `--wrap=sceVideoOutOpen` is how the handle is
known). The log has the modes offered.

`MW2_DISC_IMAGE` names the disc's image, or the folder it was unpacked into, with
the disc's own names and folders: in the title's folder or on a USB drive. The
folder is listed once at the start (the log says how long that took), read where
it lies and never written to; `game/` has the executables and all that is
written. A folder that is gone or not complete is told in a notification.

The game's executables have to be decrypted already (`runtime/install/xex.cpp`):
not compressed, or with basic or normal compression. An encrypted one is refused.

A friend's invitation shows in the middle of the picture for ten seconds, or a
quarter of the way down while a match is played, then along the top
(`runtime/ps5/invite.h`), and takes nothing from the game. Options and the touch pad together then open the
question: X accepts and O declines. Presence says which of the title's two
programs a copy runs (`online::Program`), so an invitation to the other one is
left in `waw-invite.txt` and taken up by that program, which is started for it.
One stands for a minute, and goes when what it was to does.

Experience and unlocks are earned in Find Match alone, bots included: the title's
script gives them where `onlinegame` is 1 and `xblive_privatematch` 0. The rank is
kept on each player's own console, in `saves/online/user/<xuid>/`.

## Sounds from the controller

In the multiplayer the headshot's sound and the announcer's lines when a kill streak is called in come from the
controller's speaker, or a headset plugged into it, and not from the television. Those for one that was earned, or
that a team mate or the enemy called in, stay on the television: the server's text beside such a line names the caller, and
without a match with the player's own name, or with two players of it, it is the television's. `MW2_PAD_SOUNDS=0` turns it off.

`runtime/waw_pad_sounds.cpp` knows such a sound by its alias and follows its voice to the data submitted for it. A
decoder context fed from that data (`runtime/apu/xma.cpp`) hands its samples to `runtime/ps5/pad_sounds.cpp` and gives
the title's mixer silence. Voice chat's output thread, which keeps the controller's port open for this, plays them
with the other players' voices. A sound that is not matched, or that comes while the port is shut, stays in the mix.
The log's `sound:` lines say when one was set, when its data was handed over and where it played.

## Leaderboards

World at War's multiplayer asks Xbox LIVE for its leaderboards. Here the players keep them. After a Find Match
match the title writes its own player's totals (XSessionWriteStats), which go to `saves/online/boards.bin` with the
last scores of the other players this copy has met. Copies that hear each other over the relay hand theirs over:
one offers the sum of its scores every five seconds, one that has others asks, and the rows follow. A copy speaks
for its own player alone, and up to 100 others are kept.

- Ranks count among the players kept, not the world. A friend's scores stay when he is offline, as last heard.
- The Friends filter lists everyone whose scores are kept: there are no Xbox LIVE friends.
- The boards start empty. The title writes a board only at the end of a match that counts, and nothing is worked
  out from the rank a player already has.
- A score is its owner's word. Nothing checks it.
- Copies older than this ignore the packets, and play on.
- The campaign program's boards are not kept.

`runtime/online/boards.cpp` is the store and the exchange, `runtime/waw_boards.cpp` the console's structures. The log
says `boards:` with each board written or read, and never a name.

## Frame generation

Options and the touch pad together, "Frame generation": Off, AMD or Lossless Scaling, from the next start. The title
still draws 59.94 pictures a second; the output runs at 119.88 Hz and a made picture goes out between each two of its
own, which costs about a frame of delay. It needs a screen that takes 120 Hz, and the console's resolution at Automatic
or 2160p.

- `MW2_FRAME_GEN=amd` is FSR3's optical flow and interpolation, from the pictures alone, and needs nothing more.
- `MW2_FRAME_GEN=lossless` is LSFG 3.1 with the shaders of the player's own Lossless Scaling: its `Lossless.dll` goes in
  a folder `lossless` in the title's own (`/data/homebrew/<title>/lossless/Lossless.dll`). Its SPIR-V is used where the
  file has it (3.2.2 and earlier); newer ones have Direct3D bytecode alone, which is translated. The log names no more
  of the file than its size and which shaders it had.
- A title below 57 frames a second for two seconds gets its own pictures alone for 10 seconds, then for up to a minute.
- The made picture has no 2D of its own. The renderer keeps the frame as it was before the title drew its words, gauges
  and menus over it (`BeforeDraw`, `renderer_resolve.cpp`); pictures are made from those, and the 2D of the title's own
  frame is laid over them as it stands (`shaders/hold.comp`). It is told apart by what it samples: the scene comes out
  of the frame's own copies, the 2D out of the disc's textures.
- A frame without a scene (menus, loading, films) is shown as it is, and nothing is made.
- The counter shows "Game 60 / Shown 120 (AMD)", or "(Lossless)", the second being pictures really handed to the display.
- `waw-fps.txt` has the graphics chip's time for a made picture.

`runtime/ps5/frame_gen.cpp` is the choice and the pace, `runtime/gpu/vulkan/frame_maker.cpp` the making,
`presenter.cpp` the order they go out in. `tests/frame_maker_test.cpp` runs both on a software Vulkan.

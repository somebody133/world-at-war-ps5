// XamVoice* -- the headset, for voice chat in multiplayer.
//
// The title's voice library (XHV) is linked into the executable and runs as
// recompiled code: the voice activity detector, the speech codec and the
// network framing are all its own, and what it sends rides at the end of the
// title's ordinary datagrams, so the lan and relay services carry it as they
// carry everything else. All it asks of XAM is a headset: somewhere to get
// microphone samples from and somewhere to send the other players' to.
//
// The headset is a queue of packets in each direction (XamVoiceSubmitPacket).
// A packet is 28 bytes of guest memory, described by Packet below, and XHV
// polls its status word rather than waiting on anything.
//
//   Capture (direction 1). XHV hands over a buffer and asks for `size` bytes
//   in the headset's wire format (format 1). Its buffer is four times that
//   size, because it decodes in place to 16 kHz 16-bit samples, and a
//   completed packet whose format reads 0 is taken as already decoded
//   (one function). So the microphone's samples go in
//   as they are, big-endian: four times the bytes asked for, format 0. XHV
//   turns the size back down when it queues the packet again.
//
//   Playback (direction 0). XHV plays the other players through the title's
//   XAudio2, into a mix with a channel for each local player, and its effect
//   on that mix (a loop) takes a player's channel out three
//   mixer frames at a time, brings the 768 samples down to 128 at 8 kHz, and
//   encodes them to the headset's format, 4-bit ADPCM, with its own coder:
//   64 bytes every 16 ms. That coder is called back to decode them (title.h,
//   T_XHV_AdpcmCoder), which is exact where a second implementation of it
//   here could only be close. So the earpiece is 8 kHz though the microphone
//   is 16, and it runs at the pace of the sound output: a run whose mixer
//   falls behind (MW2_NO_AUDIO on Windows does) hears voices slowed with it.
//   XHV scales the samples by the profile's voice volume, which is why an
//   unset one reads as 100 (profile.cpp): at 0 every packet is silence.
//
// The console's title is open microphone: it has no push-to-talk and sends
// whenever its detector hears speech. So the gate is here. Voice is off unless
// MW2_VOICE=1, and then the microphone's samples are replaced by silence
// unless the push-to-talk key or button is held (MW2_VOICE_PTT=0 for an open
// microphone). Silence is still delivered at the microphone's pace, because
// XHV times its work by the packets coming back.
#include <ppc_recomp_shared.h>
#include "title.h"
#include "kernel.h"
#include "voice.h"
#include "../crash.h"
#include "../diagnostics.h"
#include "../env.h"
#include "../guest.h"
#include "../log.h"
#include "../away.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

// All of it exists only for a title whose coder has been located (title.h):
// without the coder what the other players say cannot be decoded.

// A title whose voice library has not been looked at: no headset, and the
// answers these imports gave before there was voice chat.
bool kernel::voice::On() { return false; }
void kernel::voice::Mix(float*, uint32_t, uint32_t) {}

PPC_FUNC(__imp__XamVoiceCreate)         { ctx.r3.u64 = 0; }
PPC_FUNC(__imp__XamVoiceHeadsetPresent) { ctx.r3.u64 = 0; }
PPC_FUNC(__imp__XamVoiceSubmitPacket)   { ctx.r3.u64 = 0; }
PPC_FUNC(__imp__XamVoiceClose)          { ctx.r3.u64 = 0; }


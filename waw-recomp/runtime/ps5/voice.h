#pragma once
// Voice chat on a PlayStation 5 (voice/engine.h, voice/link.h): the microphone
// in the controller, or in a headset plugged into it, and the controller's
// speaker or that headset for the other players.
//
// Nothing is captured until voice chat is on (MW2_VOICE, off unless the player
// turns it on) and somebody else in the session has it on too, or the player
// asks to hear himself. The controller's own mute button silences it at any
// time: that is the console's, and it is kept to.
#ifdef MW2_PS5
#include <cstdint>

namespace ps5::voice
{
    // Before the title's code runs: the threads, when voice chat is on, and the
    // output's alone when the title's own sounds go to it (pad_sounds.h).
    void Begin();

    // The player's choices, from the settings (MW2_VOICE, MW2_VOICE_VOLUME in
    // percent, MW2_VOICE_TV) and then the debug menu's. They hold at once.
    bool On();
    void SetOn(bool on);
    uint32_t Volume();
    void SetVolume(uint32_t percent);
    bool OnTv();                         // the other players from the television, with the game
    void SetOnTv(bool tv);

    enum class Microphone { Closed, Working, Muted, Missing, Refused };
    Microphone State();
    uint32_t Others();                   // in the session with voice chat on

    // Records three seconds, sends them through the codec and the buffer as if
    // to another player, and plays what comes out. Nobody else hears it.
    enum class Test { Idle, Recording, Playing };
    void StartTest();
    Test Testing();

    // Whether the controller, or a headset on it, takes sound now.
    bool SpeakerOpen();

    // From the main output's thread: adds the voices to a stereo block when
    // they are to come from the television, and the title's sounds for the
    // controller when that takes none.
    void MixInto(float* stereo, uint32_t frames);
    // Ends the threads and closes the ports, for a test.
    void Shut();
}
#endif

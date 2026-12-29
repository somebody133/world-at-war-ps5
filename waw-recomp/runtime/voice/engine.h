#pragma once
// Voice chat of the runtime's own: what one player says, made into packets, and
// the others' packets made into sound. It has nothing to do with the title's
// voice library, whose headset link is 4-bit ADPCM at 8 kHz (kernel/voice.cpp).
//
// Speech is Opus at 48 kHz, 20 ms a frame, the rate the console's microphone
// and speaker run at, so nothing is resampled on the way. A packet carries one
// frame or more. Each speaker has a buffer that waits a little longer when the
// network is uneven, and a lost frame is rebuilt from the one after it or
// guessed from the one before. The voices are added and limited, never clipped.
//
// No threads, no clock, no network: whoever calls it has those
// (voice/link.h, ps5/voice.h), and a test runs it with lost, late and doubled
// packets (tests/voice_engine_test.cpp).
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

struct OpusEncoder;
struct OpusDecoder;

namespace voice
{
    constexpr uint32_t kRate = 48000;
    constexpr uint32_t kFrame = 960;               // samples in 20 ms
    constexpr size_t kLargestPacket = 1200;
    constexpr uint32_t kMostFrames = 6;            // in one packet

    // One player's microphone. `rate` is 48000 or 16000, which Opus takes as it is.
    class Talker
    {
    public:
        explicit Talker(uint32_t rate = kRate);
        ~Talker();
        Talker(const Talker&) = delete;
        Talker& operator=(const Talker&) = delete;

        // Frames to put in a packet: more is fewer packets, and later speech.
        void Bundle(uint32_t frames);
        // Samples in; true when `packet` is one to send. A silence is not sent,
        // but for a word now and then.
        bool Take(const int16_t* samples, uint32_t count, std::vector<uint8_t>& packet);
        // What was begun is dropped: the microphone was closed or muted.
        void Break();

    private:
        bool Close(std::vector<uint8_t>& packet);

        OpusEncoder* encoder_ = nullptr;
        const uint32_t frame_;                     // samples in 20 ms at `rate`
        uint32_t bundle_ = 2;
        std::vector<int16_t> waiting_;
        std::array<std::vector<uint8_t>, kMostFrames> frames_;
        uint32_t held_ = 0;
        uint32_t next_ = 0, first_ = 0;            // frame numbers
        bool begins_ = true;                       // speech starts here, after a silence
    };

    struct Counts
    {
        uint64_t packets = 0, frames = 0;          // that arrived
        uint64_t late = 0, doubled = 0, refused = 0;
        uint64_t rebuilt = 0, guessed = 0;         // frames lost, by what was done about them
        uint64_t starved = 0, skipped = 0;         // speech that ran dry; frames left out to catch up
        uint32_t wait = 0;                         // the longest buffer, in ms, now
        uint64_t limited = 0;                      // blocks turned down by the limiter
    };

    // Everybody else's voices. Not for two threads at once.
    class Listener
    {
    public:
        Listener();
        ~Listener();
        Listener(const Listener&) = delete;
        Listener& operator=(const Listener&) = delete;

        // A packet from a player. False for one that is not a voice packet.
        bool Hear(uint64_t from, const uint8_t* packet, size_t size);
        void Forget(uint64_t from);
        // Adds nothing, writes `count` samples at 48 kHz, -1 to 1. False, and
        // silence, when nobody is speaking.
        bool Mix(float* samples, uint32_t count, float volume);
        // Who is heard now.
        std::vector<uint64_t> Speaking() const;
        const Counts& Totals();

    private:
        struct Speaker;
        void Next(Speaker& speaker);
        void Turn();

        static constexpr uint32_t kBlock = 240;    // what the limiter looks at, 5 ms
        std::map<uint64_t, std::unique_ptr<Speaker>> speakers_;
        std::array<float, kBlock> ahead_{}, out_{};
        float aheadGain_ = 1, gain_ = 1;           // what `ahead_` asks for; what is applied
        uint32_t left_ = 0;                        // of out_
        bool sounding_ = false;
        uint32_t quiet_ = 2;                       // blocks since anybody was heard
        float volume_ = 1;
        Counts counts_;
    };
}

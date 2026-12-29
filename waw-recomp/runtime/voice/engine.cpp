#include "engine.h"

#include <opus.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
    // A packet: 'V', the version, flags, the count of frames, the first one's
    // number (big-endian), a length for each (big-endian), and the frames. A
    // frame of no length is a silence.
    constexpr uint8_t kMark = 'V', kVersion = 1, kBegins = 1;
    constexpr size_t kHeader = 8, kLargestFrame = 180;
    constexpr int kBitRate = 40000;
    constexpr uint32_t kAhead = 64;                // frames a buffer holds, 1.3 s
    constexpr uint32_t kLeast = 2, kMost = 10;     // frames waited for before speech is heard
    constexpr uint32_t kGuesses = 5;               // in a row, before a voice is taken to have stopped

    uint32_t Big(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
}

voice::Talker::Talker(uint32_t rate) : frame_(rate / 50)
{
    int error = 0;
    encoder_ = opus_encoder_create(int(rate), 1, OPUS_APPLICATION_VOIP, &error);
    if (error != OPUS_OK) { encoder_ = nullptr; return; }
    opus_encoder_ctl(encoder_, OPUS_SET_BITRATE(kBitRate));
    opus_encoder_ctl(encoder_, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(encoder_, OPUS_SET_COMPLEXITY(8));
    opus_encoder_ctl(encoder_, OPUS_SET_VBR(1));
    // Each frame carries a rough copy of the one before, for when that is lost.
    opus_encoder_ctl(encoder_, OPUS_SET_INBAND_FEC(1));
    opus_encoder_ctl(encoder_, OPUS_SET_PACKET_LOSS_PERC(10));
    opus_encoder_ctl(encoder_, OPUS_SET_DTX(1));
}

voice::Talker::~Talker() { if (encoder_) opus_encoder_destroy(encoder_); }

void voice::Talker::Bundle(uint32_t frames) { bundle_ = std::clamp(frames, 1u, kMostFrames); }

void voice::Talker::Break()
{
    waiting_.clear();
    held_ = 0;
    begins_ = true;
}

bool voice::Talker::Close(std::vector<uint8_t>& packet)
{
    packet = { kMark, kVersion, uint8_t(begins_ ? kBegins : 0), uint8_t(held_),
               uint8_t(first_ >> 24), uint8_t(first_ >> 16), uint8_t(first_ >> 8), uint8_t(first_) };
    for (uint32_t i = 0; i < held_; i++)
    {
        packet.push_back(uint8_t(frames_[i].size() >> 8));
        packet.push_back(uint8_t(frames_[i].size()));
    }
    for (uint32_t i = 0; i < held_; i++) packet.insert(packet.end(), frames_[i].begin(), frames_[i].end());
    held_ = 0;
    begins_ = false;
    return true;
}

bool voice::Talker::Take(const int16_t* samples, uint32_t count, std::vector<uint8_t>& packet)
{
    if (!encoder_) return false;
    waiting_.insert(waiting_.end(), samples, samples + count);
    if (waiting_.size() < frame_) return false;
    uint8_t made[kLargestFrame];
    const int size = opus_encode(encoder_, waiting_.data(), int(frame_), made, sizeof made);
    waiting_.erase(waiting_.begin(), waiting_.begin() + frame_);
    const uint32_t number = next_++;
    // Two bytes or fewer is Opus saying that nothing needs sending.
    if (size <= 2)
    {
        const bool sends = held_ && Close(packet);
        begins_ = true;
        return sends;
    }
    if (!held_) first_ = number;
    frames_[held_++].assign(made, made + size);
    return held_ >= bundle_ && Close(packet);
}

struct voice::Listener::Speaker
{
    OpusDecoder* decoder = nullptr;
    std::array<std::vector<uint8_t>, kAhead> frames;   // by number
    std::array<bool, kAhead> begins{};
    uint32_t next = 0, newest = 0;                     // the next to play, and the last that came
    bool known = false;                                // any came
    bool playing = false;
    uint32_t wait = kLeast + 1;                        // frames to hold before playing
    uint32_t since = 0;                                // turns with frames held and not yet played
    uint32_t guesses = 0, smooth = 0;
    std::array<float, kFrame> sound{};
    uint32_t left = 0;                                 // of `sound`
    float level = 0;

    ~Speaker() { if (decoder) opus_decoder_destroy(decoder); }
    std::vector<uint8_t>& At(uint32_t number) { return frames[number % kAhead]; }
    uint32_t Held() const { return known && int32_t(newest - next) >= 0 ? newest - next + 1 : 0; }
    void Clear() { for (auto& frame : frames) frame.clear(); begins.fill(false); }
};

voice::Listener::Listener() = default;
voice::Listener::~Listener() = default;

void voice::Listener::Forget(uint64_t from) { speakers_.erase(from); }

bool voice::Listener::Hear(uint64_t from, const uint8_t* packet, size_t size)
{
    const auto refuse = [&] { counts_.refused++; return false; };
    if (size < kHeader || size > kLargestPacket || packet[0] != kMark || packet[1] != kVersion) return refuse();
    const uint32_t count = packet[3], first = Big(packet + 4);
    if (!count || count > kMostFrames || size < kHeader + count * 2) return refuse();
    size_t total = kHeader + count * 2;
    for (uint32_t i = 0; i < count; i++) total += size_t(packet[kHeader + i * 2]) << 8 | packet[kHeader + i * 2 + 1];
    if (total != size) return refuse();

    auto& held = speakers_[from];
    if (!held)
    {
        held = std::make_unique<Speaker>();
        int error = 0;
        held->decoder = opus_decoder_create(int(kRate), 1, &error);
        if (error != OPUS_OK) { speakers_.erase(from); return refuse(); }
    }
    Speaker& s = *held;
    counts_.packets++;
    // Far from what was expected: the other side started again.
    if (!s.known || int32_t(first - s.next) >= int32_t(kAhead - kMostFrames) || int32_t(first - s.next) < -int32_t(kAhead))
    {
        s.Clear();
        s.known = true;
        s.playing = false;
        s.since = 0;
        s.next = first;
        s.newest = first - 1;
    }
    // It ran dry in the middle of speech: this came too late to be in time, and
    // is played after the guesses that stood in for it.
    if (s.playing && s.guesses && !(packet[2] & kBegins) && int32_t(first + count - s.next) > 0)
    {
        counts_.starved++;
        s.wait = std::min(s.wait + 1, kMost);
        s.smooth = 0;
        s.guesses = 0;
    }
    size_t at = kHeader + count * 2;
    for (uint32_t i = 0; i < count; i++)
    {
        const size_t length = size_t(packet[kHeader + i * 2]) << 8 | packet[kHeader + i * 2 + 1];
        const uint8_t* bytes = packet + at;
        at += length;
        const uint32_t number = first + i;
        if (int32_t(number - s.next) < 0)
        {
            // Not yet begun to play, an earlier one may still come first.
            if (!s.playing && int32_t(s.newest - number) < int32_t(kAhead) - 1) s.next = number;
            else
            {
                counts_.late++;
                s.smooth = 0;
                if (s.playing) s.wait = std::min(s.wait + 1, kMost);
                continue;
            }
        }
        if (!s.At(number).empty()) { counts_.doubled++; continue; }
        // 20 ms each, and nothing else: the decoder believes what a frame says.
        if (!length || length > kLargestFrame || opus_packet_get_nb_samples(bytes, int(length), int(kRate)) != int(kFrame)) continue;
        s.At(number).assign(bytes, bytes + length);
        s.begins[number % kAhead] = !i && (packet[2] & kBegins);
        if (int32_t(number - s.newest) > 0) s.newest = number;
        counts_.frames++;
    }
    return true;
}

// The speaker's next 20 ms.
void voice::Listener::Next(Speaker& s)
{
    s.left = 0;
    uint32_t held = s.Held();
    if (!s.playing)
    {
        // From the first that came: before it is a silence, or lost.
        while (held && s.At(s.next).empty()) { s.next++; held--; }
        if (!held) return;
        // Enough of it, or, a turn being 5 ms, all there will be of a short word.
        if (held < s.wait && ++s.since < s.wait * 4) return;
        s.playing = true;
        s.since = 0;
        s.guesses = 0;
    }
    auto done = [&](int samples) {
        // A frame that is damaged is a silence as long.
        if (samples != int(kFrame)) s.sound.fill(0);
        s.left = kFrame;
        float peak = 0;
        for (uint32_t i = 0; i < s.left; i++) peak = std::max(peak, std::fabs(s.sound[i]));
        s.level = peak;
    };
    auto& frame = s.At(s.next);
    if (!frame.empty())
    {
        // More than was meant to be held, as after a stall or with two clocks
        // that differ: a quiet frame is left out, or any when it is much more.
        done(opus_decode_float(s.decoder, frame.data(), int(frame.size()), s.sound.data(), int(kFrame), 0));
        frame.clear();
        s.begins[s.next % kAhead] = false;
        s.next++;
        s.guesses = 0;
        // Ten seconds with nothing late: a little less waiting.
        if (++s.smooth >= 500 && s.wait > kLeast) { s.wait--; s.smooth = 0; }
        const uint32_t now = s.Held();
        if ((now > s.wait + 3 && s.level < 0.02f) || now > s.wait + 12) 
        {
            counts_.skipped++;
            Next(s);
        }
        return;
    }
    if (held)
    {
        // Lost, or silence between two words: the next that came knows.
        uint32_t ahead = 1;
        while (ahead < held && s.At(s.next + ahead).empty()) ahead++;
        if (ahead > kGuesses || s.begins[(s.next + ahead) % kAhead])
        {
            s.next += ahead;
            s.playing = false;                     // speech starts anew, with its wait
            return;
        }
        const auto& after = s.At(s.next + ahead);
        if (ahead == 1)
        {
            done(opus_decode_float(s.decoder, after.data(), int(after.size()), s.sound.data(), int(kFrame), 1));
            counts_.rebuilt++;
        }
        else
        {
            done(opus_decode_float(s.decoder, nullptr, 0, s.sound.data(), int(kFrame), 0));
            counts_.guessed++;
        }
        s.next++;
        return;
    }
    // Nothing left: the end of a word, or a network that is behind.
    if (++s.guesses > kGuesses)
    {
        s.playing = false;
        s.level = 0;
        return;
    }
    done(opus_decode_float(s.decoder, nullptr, 0, s.sound.data(), int(kFrame), 0));
    const float from = 1.0f - float(s.guesses - 1) / kGuesses, to = 1.0f - float(s.guesses) / kGuesses;
    for (uint32_t i = 0; i < s.left; i++) s.sound[i] *= from + (to - from) * float(i) / float(s.left);
}

// The next block of the mix, one behind what is decoded: the gain it is given
// has already come down by the time a loud one starts.
void voice::Listener::Turn()
{
    std::array<float, kBlock> sum{};
    bool any = false;
    for (auto& [id, held] : speakers_)
    {
        Speaker& s = *held;
        if (!s.left) Next(s);
        if (!s.left) continue;
        any = true;
        const float* sound = s.sound.data() + (s.sound.size() - s.left);
        for (uint32_t i = 0; i < kBlock; i++) sum[i] += sound[i] * volume_;
        s.left -= kBlock;
    }
    float peak = 0;
    for (const float x : sum) peak = std::max(peak, std::fabs(x));
    const float asks = peak > 0.95f ? 0.95f / peak : 1.0f;
    if (asks < 1) counts_.limited++;
    // Down at once, and back up over a third of a second or so.
    const float target = std::min({ aheadGain_, asks, gain_ + 0.015f });
    for (uint32_t i = 0; i < kBlock; i++)
        out_[i] = ahead_[i] * (gain_ + (target - gain_) * float(i + 1) / float(kBlock));
    gain_ = target;
    ahead_ = sum;
    aheadGain_ = asks;
    quiet_ = any ? 0 : quiet_ + 1;
    sounding_ = quiet_ < 2;
    left_ = kBlock;
}

bool voice::Listener::Mix(float* samples, uint32_t count, float volume)
{
    volume_ = volume;
    bool any = false;
    for (uint32_t i = 0; i < count;)
    {
        if (!left_) Turn();
        const uint32_t take = std::min(left_, count - i);
        std::copy_n(out_.data() + (kBlock - left_), take, samples + i);
        any = any || sounding_;
        left_ -= take;
        i += take;
    }
    return any;
}

std::vector<uint64_t> voice::Listener::Speaking() const
{
    std::vector<uint64_t> out;
    for (const auto& [id, s] : speakers_) if (s->playing && s->level > 0.01f) out.push_back(id);
    return out;
}

const voice::Counts& voice::Listener::Totals()
{
    counts_.wait = 0;
    for (const auto& [id, s] : speakers_) counts_.wait = std::max(counts_.wait, s->wait * 20);
    return counts_;
}

// A sound short enough to be decoded whole by its first kick
// (runtime/apu/xma.cpp): what the title has not read of it yet stays in the
// ring when the title kicks again with no more to decode.
#include "runtime/apu/xma.h"
#include "runtime/guest.h"
#include "runtime/kernel/kernel.h"
#ifdef MW2_PS5
#include "runtime/ps5/pad_sounds.h"
#include "runtime/ps5/voice.h"
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
}

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
#include <sys/mman.h>

static uint8_t* g_memory = nullptr;
static uint32_t g_next = 0xA0001000u;
uint8_t* guest::Base() { return g_memory; }
namespace kernel
{
    uint32_t AllocatePhysical(uint32_t size, uint32_t) { const uint32_t at = g_next; g_next += (size + 0xFFF) & ~0xFFFu; return at; }
    uint32_t ToPhysical(uint32_t address) { return address & 0x1FFFFFFFu; }
    uint32_t FromPhysical(uint32_t address) { return address | 0xA0000000u; }
}

static float g_tone[512];
extern "C"
{
    AVPacket* av_packet_alloc(void) { return new AVPacket{}; }
    AVFrame* av_frame_alloc(void) { return new AVFrame{}; }
    const AVCodec* avcodec_find_decoder(enum AVCodecID) { return reinterpret_cast<const AVCodec*>(g_tone); }
    AVCodecContext* avcodec_alloc_context3(const AVCodec*) { return new AVCodecContext{}; }
    void avcodec_free_context(AVCodecContext** context) { delete *context; *context = nullptr; }
    int avcodec_open2(AVCodecContext*, const AVCodec*, void*) { return 0; }
    void avcodec_flush_buffers(AVCodecContext*) {}
    int avcodec_send_packet(AVCodecContext*, const AVPacket*) { return 0; }
    int avcodec_receive_frame(AVCodecContext*, AVFrame* frame) { frame->data[0] = reinterpret_cast<uint8_t*>(g_tone); return 0; }
    void av_channel_layout_default(AVChannelLayout* layout, int channels) { layout->nb_channels = channels; }
    int av_strerror(int, char* text, size_t) { *text = 0; return 0; }
    void av_log_set_callback(void (*)(void*, int, const char*, va_list)) {}
}

static uint32_t Get(uint32_t at) { uint32_t v; std::memcpy(&v, g_memory + at, 4); return __builtin_bswap32(v); }
static void Put(uint32_t at, uint32_t v) { v = __builtin_bswap32(v); std::memcpy(g_memory + at, &v, 4); }
static void PutBits(uint8_t* to, size_t at, uint32_t value, int bits)
{
    while (bits--) { if (value >> bits & 1) to[at / 8] |= uint8_t(0x80 >> at % 8); at++; }
}

#ifdef MW2_PS5
static bool g_speaker = true;
static uint32_t g_taken = 0, g_ends = 0;
bool ps5::voice::SpeakerOpen() { return g_speaker; }
void ps5::pad_sounds::Take(uint32_t, const uint8_t* samples, uint32_t frames, uint32_t channels, uint32_t rate, float gain, Place*)
{
    assert(samples[0] == 0x3F && samples[1] == 0xFF && channels == 1 && rate == 47976 && gain == 0.5f);
    g_taken += frames;
}
void ps5::pad_sounds::End(uint32_t) { g_ends++; }
#endif

int main()
{
    g_memory = static_cast<uint8_t*>(mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_memory != MAP_FAILED);
    for (float& s : g_tone) s = 0.5f;
    apu::xma::Initialise();

    // A packet of two mono frames of 200 bits, the last marked so.
    constexpr uint32_t kPacket = 0xA0100000u, kRing = 0xA0200000u;
    uint8_t* packet = g_memory + kPacket;
    packet[0] = 2 << 2; packet[2] = 1;
    PutBits(packet, 32, 200, 15); PutBits(packet, 32 + 199, 1, 1);
    PutBits(packet, 232, 200, 15);

    const uint32_t context = apu::xma::AllocateContext();
    assert(context);
    const uint32_t kicked = (0x7FEA0000u + 0x650 * 4);
    const auto write = [&] { return Get(context) >> 27; };
    const auto valid = [&] { return Get(context) >> 20 & 3; };
    constexpr uint32_t kBlocks = 24;
    Put(context, 1u | 1u << 20 | kBlocks << 22);                 // one packet, the first buffer valid
    Put(context + 4, 4u << 20 | 3u << 27 | 1u << 31);            // four blocks a pass, 48 kHz, output valid
    Put(context + 8, 32);
    Put(context + 20, kPacket & 0x1FFFFFFFu);
    Put(context + 28, kRing & 0x1FFFFFFFu);

    apu::xma::RegisterStore(kicked, 1);
    assert(valid() == 0 && write() == 8);                        // all of it, 1024 samples
    assert(Get(kRing) == 0x3FFF3FFFu && Get(kRing + 8 * 256 - 4) == 0x3FFF3FFFu);
    apu::xma::RegisterStore(kicked, 1);                          // nothing more, and nothing read
    assert(write() == 8 && Get(context + 4) >> 31);
    Put(context + 36, 5);                                        // some read
    apu::xma::RegisterStore(kicked, 1);
    assert(write() == 8);
    Put(context + 36, 8);                                        // and all: read == write
    apu::xma::RegisterStore(kicked, 1);
    assert(write() == 8 && (Get(context + 36) & 31) == 8);
    apu::xma::ReleaseContext(context);
    assert(Get(context) == 0);
#ifdef MW2_PS5
    // The same sound for the controller: the title's ring has as much, silent.
    const auto play = [&] {
        std::memset(g_memory + kRing, 0x11, kBlocks * 256);
        const uint32_t again = apu::xma::AllocateContext();
        assert(again == context);
        Put(context, 1u | 1u << 20 | kBlocks << 22);
        Put(context + 4, 4u << 20 | 3u << 27 | 1u << 31);
        Put(context + 8, 32);
        Put(context + 20, kPacket & 0x1FFFFFFFu);
        Put(context + 28, kRing & 0x1FFFFFFFu);
        apu::xma::RegisterStore(kicked, 1);
        assert(valid() == 0 && write() == 8);
        const uint32_t first = Get(kRing);
        assert(Get(kRing + 8 * 256 - 4) == first);
        apu::xma::ReleaseContext(context);
        return first;
    };
    static const std::atomic<float> half{ 0.5f };
    assert(!g_taken && play() == 0x3FFF3FFFu && !g_taken);       // not asked for
    apu::xma::ToController(kPacket, 2048, &half, 47976, nullptr);
    g_speaker = false;
    assert(play() == 0x3FFF3FFFu && !g_taken && !g_ends);        // no speaker: the television
    g_speaker = true;
    assert(play() == 0 && g_taken == 1024 && g_ends == 1);
    apu::xma::ToController(kPacket + 2048, 2048, &half, 47976, nullptr);          // another's data
    assert(play() == 0 && g_taken == 2048 && g_ends == 2);
    apu::xma::ToMix(kPacket + 1024, 2048);                       // the same data for another voice
    assert(play() == 0x3FFF3FFFu && g_taken == 2048);
#endif
}

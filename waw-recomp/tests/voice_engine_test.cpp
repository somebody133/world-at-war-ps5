// The runtime's own voice chat (runtime/voice/engine.h): that what goes in at
// the microphone comes out the same, over a network that loses, delays and
// repeats, and that several voices at once are not distorted.
#include "runtime/voice/engine.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace
{
    constexpr double kPi = 3.14159265358979;

    // Vowels of a changing pitch, with a word's loudness: silences between are
    // told from the speech, as a person's are.
    std::vector<int16_t> Speech(uint32_t rate, double seconds, double pitch = 130, double loud = 0.35)
    {
        std::vector<int16_t> out(size_t(rate * seconds));
        double phase = 0;
        for (size_t i = 0; i < out.size(); i++)
        {
            const double t = double(i) / rate, word = std::fmod(t, 1.5);
            phase += pitch * (1 + 0.12 * std::sin(2 * kPi * 0.7 * t)) / rate;
            const double loudness = word < 1.1 ? std::pow(std::sin(kPi * word / 1.1), 0.5) : 0;
            double x = 0;
            for (int h = 1; h <= 30; h++)
            {
                const double f = h * pitch;
                double gain = 0.02 / h;
                for (const double formant : { 650.0, 1100.0 + 300 * std::sin(t * 3), 2500.0 })
                    gain += std::exp(-std::pow((f - formant) / 180, 2)) * (formant > 2000 ? 0.3 : 1);
                x += gain * std::sin(2 * kPi * h * phase);
            }
            out[i] = int16_t(std::clamp(x * loud * loudness * 8000, -32000.0, 32000.0));
        }
        return out;
    }

    struct Network { double loss = 0; int jitterMs = 0; double doubled = 0; double clock = 1; uint32_t bundle = 2; };

    struct Result { std::vector<float> sound; voice::Counts counts; size_t packets = 0, bytes = 0; };

    Result Through(const std::vector<int16_t>& in, uint32_t rate, const Network& net, uint32_t seed = 1)
    {
        std::mt19937 random(seed);
        std::uniform_real_distribution<double> chance(0, 1);
        voice::Talker talker(rate);
        talker.Bundle(net.bundle);
        voice::Listener listener;
        std::multimap<double, std::vector<uint8_t>> air;
        Result out;
        std::vector<uint8_t> packet;
        const uint32_t grain = 256;
        size_t at = 0;
        for (double now = 0; now < double(in.size()) / rate + 1; now += double(grain) / 48000)
        {
            for (; at + grain <= in.size() && double(at + grain) / rate * net.clock <= now; at += grain)
                if (talker.Take(in.data() + at, grain, packet))
                {
                    out.packets++;
                    out.bytes += packet.size();
                    for (int copies = chance(random) < net.doubled ? 2 : 1; copies--;)
                        if (chance(random) >= net.loss) air.emplace(now + 0.04 + chance(random) * net.jitterMs / 1000, packet);
                }
            while (!air.empty() && air.begin()->first <= now)
            {
                assert(listener.Hear(7, air.begin()->second.data(), air.begin()->second.size()));
                air.erase(air.begin());
            }
            float block[grain];
            listener.Mix(block, grain, 1);
            out.sound.insert(out.sound.end(), block, block + grain);
        }
        out.counts = listener.Totals();
        return out;
    }

    // How alike two sounds are, 0 to 1, from the loudness of 24 bands every
    // 20 ms: what is lost, repeated or distorted shows, a delay does not.
    std::vector<std::vector<double>> Bands(const std::vector<float>& x, size_t hop)
    {
        std::vector<std::vector<double>> out;
        const size_t n = 960;
        for (size_t at = 0; at + n <= x.size(); at += hop)
        {
            std::vector<double> frame;
            for (int b = 0; b < 24; b++)
            {
                const double f = 120 * std::pow(6000.0 / 120, b / 23.0), w = 2 * std::cos(2 * kPi * f / 48000);
                double a = 0, c = 0;
                for (size_t i = 0; i < n; i++)
                {
                    const double hann = 0.5 - 0.5 * std::cos(2 * kPi * double(i) / n), s = x[at + i] * hann + w * a - c;
                    c = a; a = s;
                }
                frame.push_back(std::log10(1e-4 + (a * a + c * c - w * a * c) / double(n * n) * 1e4));
            }
            out.push_back(frame);
        }
        return out;
    }

    double Alike(const std::vector<float>& in, const std::vector<float>& out)
    {
        double best = -1;
        const auto a = Bands(in, 960), b = Bands(out, 480);
        for (int shift = 0; shift <= 40; shift += 1)
        {
            double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0, count = 0;
            for (size_t i = 0; i < a.size() && i * 2 + size_t(shift) < b.size(); i++)
                for (size_t k = 0; k < 24; k++)
                {
                    const double p = a[i][k], q = b[i * 2 + size_t(shift)][k];
                    sa += p; sb += q; saa += p * p; sbb += q * q; sab += p * q;
                    count++;
                }
            best = std::max(best, (count * sab - sa * sb) / std::sqrt((count * saa - sa * sa) * (count * sbb - sb * sb)));
        }
        return best;
    }

    std::vector<float> Floats(const std::vector<int16_t>& in)
    {
        std::vector<float> out;
        for (const int16_t x : in) out.push_back(float(x) / 32768);
        return out;
    }

    void Save(const char* name, const std::vector<float>& sound)
    {
        const char* folder = std::getenv("VOICE_TEST_OUT");
        if (!folder) return;
        std::FILE* file = std::fopen((std::string(folder) + "/" + name).c_str(), "wb");
        for (const float x : sound) { const int16_t v = int16_t(std::lrint(std::clamp(x, -1.0f, 1.0f) * 32767)); std::fwrite(&v, 2, 1, file); }
        std::fclose(file);
    }

    double Peak(const std::vector<float>& x) { double p = 0; for (const float v : x) p = std::max(p, double(std::fabs(v))); return p; }
}

int main()
{
    const auto speech = Speech(48000, 12);
    const auto original = Floats(speech);
    Save("original.raw", original);
    const auto run = [&](const char* name, const Network& net, double least) {
        const Result r = Through(speech, 48000, net);
        const double alike = Alike(original, r.sound);
        std::printf("%-10s alike %.3f, %zu packets, %.0f kbit/s; late %llu rebuilt %llu guessed %llu starved %llu skipped %llu wait %u ms\n", name,
                    alike, r.packets, double(r.bytes) * 8 / 12000, (unsigned long long)r.counts.late, (unsigned long long)r.counts.rebuilt,
                    (unsigned long long)r.counts.guessed, (unsigned long long)r.counts.starved, (unsigned long long)r.counts.skipped, r.counts.wait);
        Save((std::string(name) + ".raw").c_str(), r.sound);
        assert(alike > least);
        assert(Peak(r.sound) <= 0.951);
        return r;
    };
    const Result clean = run("clean", {}, 0.97);
    assert(!clean.counts.late && !clean.counts.rebuilt && !clean.counts.guessed && !clean.counts.starved);
    run("jitter", { .jitterMs = 60 }, 0.93);
    run("loss", { .loss = 0.05, .jitterMs = 20, .bundle = 1 }, 0.93);
    run("bundled", { .loss = 0.05, .jitterMs = 20 }, 0.90);
    run("doubled", { .jitterMs = 20, .doubled = 0.3 }, 0.95);
    run("fast", { .clock = 0.995 }, 0.90);
    run("slow", { .clock = 1.005 }, 0.90);

    // The other rate a microphone may give.
    const Result narrow = Through(Speech(16000, 12), 16000, {});
    const double alike = Alike(original, narrow.sound);
    std::printf("16 kHz     alike %.3f\n", alike);
    assert(alike > 0.93);

    // Silence sends next to nothing, and is silence.
    const Result silent = Through(std::vector<int16_t>(48000 * 10), 48000, {});
    std::printf("silence    %zu packets in 10 s, peak %.5f\n", silent.packets, Peak(silent.sound));
    assert(silent.packets < 60 && Peak(silent.sound) < 0.001);

    // Six loud players at once are turned down and not cut off: no sample
    // touches the limit's top for long, as a clipped wave's do.
    {
        voice::Listener listener;
        std::vector<std::unique_ptr<voice::Talker>> talkers;
        std::vector<std::vector<int16_t>> voices;
        for (int i = 0; i < 6; i++) { talkers.push_back(std::make_unique<voice::Talker>()); voices.push_back(Speech(48000, 4, 100 + 17 * i, 1.2)); }
        std::vector<float> sound;
        std::vector<uint8_t> packet;
        for (size_t at = 0; at + 240 <= voices[0].size(); at += 240)
        {
            for (int i = 0; i < 6; i++)
                if (talkers[i]->Take(voices[i].data() + at, 240, packet)) assert(listener.Hear(uint64_t(i), packet.data(), packet.size()));
            float block[240];
            listener.Mix(block, 240, 2);
            sound.insert(sound.end(), block, block + 240);
        }
        size_t flat = 0, run = 0;
        for (size_t i = 1; i < sound.size(); i++) { run = std::fabs(sound[i]) > 0.9f && std::fabs(sound[i] - sound[i - 1]) < 1e-5f ? run + 1 : 0; flat = std::max(flat, run); }
        std::printf("six        peak %.3f, longest flat top %zu samples, %llu blocks turned down\n", Peak(sound), flat, (unsigned long long)listener.Totals().limited);
        assert(Peak(sound) <= 0.951 && Peak(sound) > 0.5 && flat < 4 && listener.Totals().limited);
        Save("six.raw", sound);
    }

    // Strangers' bytes.
    {
        voice::Listener listener;
        voice::Talker talker;
        std::mt19937 random(3);
        std::vector<uint8_t> packet, good;
        for (size_t at = 0; good.empty(); at += 960) if (talker.Take(speech.data() + 9600 + at, 960, packet)) good = packet;
        for (size_t size = 0; size < good.size(); size++) assert(!listener.Hear(1, good.data(), size));
        for (int i = 0; i < 20000; i++)
        {
            packet = good;
            for (int n = 1 + int(random() % 6); n--;) packet[random() % packet.size()] = uint8_t(random());
            if (random() % 4 == 0) packet.resize(random() % packet.size());
            listener.Hear(random() % 4, packet.data(), packet.size());
            float block[256];
            if (i % 3 == 0) { listener.Mix(block, 256, 4); for (const float x : block) assert(std::fabs(x) <= 0.951f); }
        }
        listener.Forget(1);
    }
    std::printf("voice engine ok\n");
}

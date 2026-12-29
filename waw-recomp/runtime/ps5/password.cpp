#ifdef MW2_PS5
#include "password.h"
#include "../log.h"
#include "../online/siphash.h"

#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>

extern "C" int sysctl(const int* name, unsigned names, void* old, size_t* oldSize, const void* value, size_t valueSize);

namespace
{
    std::mutex g_lock;
    std::array<uint64_t, 2> g_key{};
    uint64_t g_count = 0;
    bool g_seeded = false;

    uint64_t Now()
    {
        timespec now{};
        clock_gettime(CLOCK_MONOTONIC, &now);
        return uint64_t(now.tv_sec) << 32 ^ uint64_t(now.tv_nsec) ^ __builtin_ia32_rdtsc();
    }

    void SeedLocked()
    {
        g_seeded = true;
        // Whatever each gives goes in: one good one is enough.
        const auto stir = [](const uint64_t (&with)[2]) {
            const uint64_t low = online::Sip(g_key, with[0]), high = online::Sip(g_key, ~with[1]);
            g_key = { low ^ with[1], high ^ with[0] };
        };
        uint64_t part[2] = {};
        size_t size = sizeof part;
        constexpr int kRandom[2] = { 1, 37 };      // CTL_KERN, KERN_ARND
        const bool asked = sysctl(kRandom, 2, part, &size, nullptr, 0) == 0 && size == sizeof part && (part[0] || part[1]);
        stir(part);
        part[0] = part[1] = 0;
        const int file = open("/dev/urandom", O_RDONLY);
        const bool read_ = file >= 0 && read(file, part, sizeof part) == long(sizeof part);
        if (file >= 0) close(file);
        stir(part);
        arc4random_buf(part, sizeof part);
        stir(part);
        if (!asked && !read_) LOGW("ps5: the console gave no random numbers; they come from its clocks");
        else LOGI("ps5: random numbers from the console (%d, %d)", asked, read_);
    }
}

void ps5::Random(void* bytes, size_t size)
{
    std::lock_guard lock(g_lock);
    if (!g_seeded) SeedLocked();
    auto* out = static_cast<uint8_t*>(bytes);
    while (size)
    {
        const uint64_t time[2] = { Now(), ++g_count };
        g_key[0] ^= online::Sip(g_key, time[0]);
        const uint64_t word = online::Sip(g_key, time[1]);
        const size_t take = std::min(size, sizeof word);
        std::memcpy(out, &word, take);
        out += take;
        size -= take;
    }
    // What was given cannot be worked out from what is kept.
    g_key = { online::Sip(g_key, ~0ull), online::Sip(g_key, ~1ull) };
}

std::string ps5::NewPassword()
{
    // No 0 and O, no 1, l and I.
    constexpr std::string_view kNumbers = "23456789", kSmall = "abcdefghijkmnopqrstuvwxyz",
                               kCapitals = "ABCDEFGHJKLMNPQRSTUVWXYZ", kSymbols = "!@#$%&*+?";
    const std::string all = std::string(kNumbers) + std::string(kSmall) + std::string(kCapitals) + std::string(kSymbols);
    // Made whole until one has all four, so that no place is likelier to be a
    // number than another.
    for (;;)
    {
        std::string out;
        while (out.size() < 10)
        {
            uint8_t byte;
            Random(&byte, 1);
            if (byte < 256 / all.size() * all.size()) out += all[byte % all.size()];
        }
        const auto has = [&](std::string_view kind) { return out.find_first_of(kind) != std::string::npos; };
        if (has(kNumbers) && has(kSmall) && has(kCapitals) && has(kSymbols)) return out;
    }
}

bool ps5::OldPassword(const std::string& text)
{
    return text.size() == 8 && text.find_first_not_of("abcdefghjkmnpqrstuvwxyz23456789") == std::string::npos;
}
#endif  // MW2_PS5

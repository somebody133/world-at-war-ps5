#include "checks.h"

#include "runtime/guest_memory.h"
#include "runtime/gpu/memory_watch.h"

#include <ps5platform/context.h>
#include <ps5platform/kernel.h>

#include <atomic>
#include <cfloat>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <unistd.h>

namespace
{
    using Clock = std::chrono::steady_clock;
    std::atomic<int> g_watched{ 0 }, g_touched{ 0 }, g_touchSignal{ 0 }, g_watchSignal{ 0 };
    std::atomic<uint64_t> g_pc{ 0 };

    // As runtime/crash.cpp takes them; a fault that is neither ends the title.
    void Fault(int signal, siginfo_t* info, void* context)
    {
        g_pc = uint64_t(static_cast<ucontext_t*>(context)->uc_mcontext.mc_rip);
        if (gpu::watch::HandleFault(info->si_addr)) { g_watched++; g_watchSignal = signal; return; }
        if (guest::CommitOnTouch(info->si_addr)) { g_touched++; g_touchSignal = signal; return; }
        std::fprintf(stderr, "test: signal %d at %p from %016llX: not the test's\n", signal, info->si_addr,
                     (unsigned long long)g_pc.load());
        std::fflush(stderr);
        std::signal(signal, SIG_DFL);
    }

    std::string Format(const char* format, ...) __attribute__((format(printf, 1, 2)));
    std::string Format(const char* format, ...)
    {
        char text[160];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof text, format, args);
        va_end(args);
        return text;
    }

    volatile uint32_t& At(uint32_t address) { return *reinterpret_cast<volatile uint32_t*>(guest::Base() + address); }

    double Microseconds(Clock::time_point from) { return std::chrono::duration<double, std::micro>(Clock::now() - from).count(); }
}

void checks::Run(std::vector<picture::Line>& lines)
{
    const auto say = [&](bool ok, std::string text) {
        std::fprintf(stderr, "test: %s: %s\n", ok ? "ok" : "FAILED", text.c_str());
        lines.push_back({ std::move(text), ok ? 1 : 2 });
    };

    struct sigaction action{};
    action.sa_sigaction = Fault;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    for (int signal : { SIGSEGV, SIGBUS }) sigaction(signal, &action, nullptr);

    const auto began = Clock::now();
    const bool reserved = guest::Initialise() != nullptr;
    say(reserved, Format("GAME MEMORY 4 GB SPACE, 992 MB BACKED, %.0f MS", Microseconds(began) / 1000));
    if (!reserved) return;

    // Every page of the image, the heap and the bank, and the bank again
    // through its second window.
    {
        bool ok = true;
        for (uint64_t a = 0x82000000; a < 0xC0000000; a += 0x4000) At(uint32_t(a)) = uint32_t(a) ^ 0x5A5A5A5A;
        for (uint64_t a = 0x82000000; a < 0xC0000000; a += 0x4000) ok &= At(uint32_t(a)) == (uint32_t(a) ^ 0x5A5A5A5A);
        say(ok, "EVERY PAGE KEEPS WHAT IS WRITTEN");
        ok = true;
        for (uint64_t a = 0xC0000000; a < 0xE0000000; a += 0x4000) ok &= At(uint32_t(a)) == (uint32_t(a - 0x20000000) ^ 0x5A5A5A5A);
        At(0xDFFFFFFC) = 7;
        say(ok && At(0xBFFFFFFC) == 7, "TWO WINDOWS SHOW ONE BANK");
    }
    {
        const bool zero = At(0) == 0 && At(0x40000000) == 0 && At(0xFFFFFFFC) == 0;
        say(zero && g_touched == 3, Format("NEW PAGES READ ZERO: %d FAULTS, SIGNAL %d", g_touched.load(), g_touchSignal.load()));
        const auto from = Clock::now();
        for (uint32_t i = 0; i < 256; i++) At(0x10000000 + i * 0x10000) = i;
        say(g_touched == 259, Format("BACKING ON TOUCH: %.0f US EACH", Microseconds(from) / 256));
    }
    {
        constexpr uint32_t kBank = guest::kPhysicalEnd - guest::kPhysicalBase;
        gpu::watch::Start(nullptr, kBank);
        constexpr uint32_t kPages = 256, kSpan = kPages * gpu::watch::kPageBytes;
        const uint64_t stamp = gpu::watch::Track(0x1000000, kSpan, +[] { return uint64_t(0); }, 1);
        const bool quiet = stamp && gpu::watch::Unwritten(0x1000000, kSpan, stamp);
        const auto from = Clock::now();
        // Through both windows in turn.
        for (uint32_t i = 0; i < kPages; i++) At((i & 1 ? 0xC1000000 : 0xA1000000) + i * gpu::watch::kPageBytes) = i;
        const double each = Microseconds(from) / kPages;
        say(quiet && g_watched == int(kPages) && !gpu::watch::Unwritten(0x1000000, kSpan, stamp),
            Format("WRITES SEEN: %d OF %u, %.0f US, SIGNAL %d", g_watched.load(), kPages, each, g_watchSignal.load()));
        gpu::watch::Stop();
    }
    {
        // The handler's program counter is this program's, not a neighbour of it.
        const auto here = reinterpret_cast<uintptr_t>(&checks::Run);
        const uint64_t away = g_pc > here ? g_pc - here : here - g_pc;
        say(away < 0x4000000, "FAULTS NAME THE CODE THAT MADE THEM");
    }
    {
        volatile float tiny = FLT_MIN;
        bool main = tiny / 2 != 0, thread = false;
        std::thread([&] { thread = tiny / 2 != 0; }).join();
        say(main && thread, "SMALL NUMBERS ARE KEPT, IN THREADS TOO");
    }
    {
        size_t flexible = 0, direct = 0;
        int64_t start = 0;
        sceKernelAvailableFlexibleMemorySize(&flexible);
        const bool ok = sceKernelAvailableDirectMemorySize(0, sceKernelGetDirectMemorySize(), 0x10000, &start, &direct) == 0;
        say(ok && direct > (size_t(4) << 30), Format("LEFT: %zu MB DIRECT, %zu MB FLEXIBLE", direct >> 20, flexible >> 20));
    }
    {
        const char* path = "/app0/waw-test-write.txt";
        std::FILE* file = std::fopen(path, "wb");
        const bool wrote = file && std::fputs("ok", file) >= 0;
        if (file) std::fclose(file);
        say(wrote, "THE TITLE FOLDER TAKES FILES");
        if (wrote) unlink(path);
    }
}

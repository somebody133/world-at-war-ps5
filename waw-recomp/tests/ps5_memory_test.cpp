// The PlayStation 5's guest memory (runtime/ps5/memory.cpp) under the runtime's
// own guest_memory.cpp and GPU watch, with World at War's layout and a stand-in
// for the console's direct memory (tests/ps5/). Faults are taken as
// runtime/crash.cpp takes them.
#include "runtime/guest_memory.h"
#include "runtime/gpu/memory_watch.h"
#include "runtime/ps5/ps5.h"
#include "ps5platform/shm.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace
{
    std::atomic<int> g_watched{ 0 }, g_touched{ 0 }, g_refused{ 0 };

    void Fault(int, siginfo_t* info, void*)
    {
        if (gpu::watch::HandleFault(info->si_addr)) { g_watched++; return; }
        if (guest::CommitOnTouch(info->si_addr)) { g_touched++; return; }
        g_refused++;
        _exit(9);
    }

    template <typename T> T& At(uint32_t address) { return *reinterpret_cast<T*>(guest::Base() + address); }
}

int main()
{
    struct sigaction action{};
    action.sa_sigaction = Fault;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, nullptr);
    sigaction(SIGBUS, &action, nullptr);

    assert(guest::Initialise());

    // The image, the general heap and the bank are there without a fault.
    for (uint32_t address : { 0x82000000u, 0x86FFFFFCu, 0x87000000u, 0x9FFFFFFCu, 0xA0000000u, 0xBFFFFFFCu,
                              0xC0000000u, 0xDFFFFFFCu })
        assert(At<uint32_t>(address) == 0);
    assert(g_touched == 0);

    // One bank through two windows.
    At<uint32_t>(0xA1234560) = 0x11223344;
    assert(At<uint32_t>(0xC1234560) == 0x11223344);
    At<uint32_t>(0xDFFFFFFC) = 7;
    assert(At<uint32_t>(0xBFFFFFFC) == 7);

    // A null guest pointer reads zero, and so does anywhere else nothing was
    // placed; each 64 KB faults once.
    assert(At<uint32_t>(0) == 0 && At<uint32_t>(0xFFFC) == 0 && g_touched == 1);
    assert(At<uint32_t>(0x40000000) == 0 && At<uint32_t>(0xFFFFFFFC) == 0 && g_touched == 3);
    At<uint32_t>(0x40000010) = 5;
    assert(guest::Commit(0x40000000, 0x20000) && At<uint32_t>(0x40000010) == 5);
    assert(At<uint32_t>(0x4001FFFC) == 0 && g_touched == 3);
    assert(guest::Commit(0x87000000, 0x10000));

    // Not the fault handler's: outside the space, or placed.
    assert(!guest::CommitOnTouch(guest::Base() - 1));
    assert(!guest::CommitOnTouch(guest::Base() + 0x100000000ull));
    assert(!guest::CommitOnTouch(guest::Base() + 0xA0000000u));
    assert(!guest::CommitOnTouch(guest::Base() + 0x82000000u));

    // Many threads into the same untouched units: nothing written is lost.
    {
        std::vector<std::thread> threads;
        std::atomic<bool> go{ false };
        for (uint32_t t = 0; t < 8; t++)
            threads.emplace_back([&, t] {
                while (!go) {}
                for (uint32_t unit = 0; unit < 256; unit++) At<uint32_t>(0x10000000 + unit * 0x10000 + t * 4) = unit + t + 1;
            });
        go = true;
        for (auto& thread : threads) thread.join();
        for (uint32_t unit = 0; unit < 256; unit++)
            for (uint32_t t = 0; t < 8; t++) assert(At<uint32_t>(0x10000000 + unit * 0x10000 + t * 4) == unit + t + 1);
    }

    // The GPU's watch: 16 KB pages, a write through either window seen once.
    static_assert(gpu::watch::kPageBytes == 16384);
    constexpr uint32_t kBank = guest::kPhysicalEnd - guest::kPhysicalBase;
    std::vector<uint8_t> shadow(kBank);
    gpu::watch::Start(shadow.data(), kBank);
    const auto completed = +[] { return uint64_t(0); };
    const int touchedBefore = g_touched;
    At<uint32_t>(0xA0100000) = 42;
    assert(gpu::watch::Serve(0x100000, 0x8000, 1, completed, 1));
    uint32_t copied;
    std::memcpy(&copied, shadow.data() + 0x100000, 4);
    assert(copied == 42);
    At<uint32_t>(0xC0100004) = 1;
    At<uint32_t>(0xA0100008) = 1;           // the same page, writable by now
    assert(g_watched == 1);
    At<uint32_t>(0xA0104000) = 1;
    assert(g_watched == 2 && g_touched == touchedBefore);
    gpu::watch::Stop();

    // No direct memory left is a refusal, not a crash.
    ps5::memory::Release();
    fake::g_directLeft = 0x10000000;
    assert(!guest::Initialise());
    assert(g_refused == 0);
    std::puts("ps5 memory: ok");
}
